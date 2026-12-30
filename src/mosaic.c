/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    mosaic.c
 * @brief   The pictures of several cameras in one, scaled by the hardware
 *
 * The scaler (MSC) is a part of the VPAC, as the ISP. It has two halves that
 * work at the same time, one for each tile. It writes at once into the picture
 * for the display: each tile is an image in a part of its memory.
 */
#include "mosaic.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <TI/tivx.h>
#include <TI/hwa_kernels.h>
#include <TI/hwa_vpac_msc.h>

#include "vision.h"

struct picture {
    vx_image image;
    vx_graph graph;
    vx_image tiles[MOSAIC_TILES];
    vx_node nodes[MOSAIC_TILES];
    struct isp_buffer buffer;
};

struct mosaic {
    vx_context context;             /* NULL: the library is not in use */
    vx_user_data_object coefficients;   /* of the filter */
    vx_user_data_object crops[MOSAIC_TILES];
    int count;
    struct picture pictures[ISP_PICTURES];
};

/* The memory still belongs to the image: only look where it is */
static int find_buffer(struct picture *picture, int width, int height)
{
    vx_rectangle_t all = { 0, 0, (vx_uint32)width, (vx_uint32)height };
    vx_imagepatch_addressing_t layout[2];
    uint8_t *planes[2];

    for (vx_uint32 i = 0; i < 2; i++) {
        vx_map_id map;
        void *data = NULL;

        if (vision_check(vxMapImagePatch(picture->image, &all, i, &map,
                                         &layout[i], &data, VX_WRITE_ONLY,
                                         VX_MEMORY_TYPE_HOST, VX_NOGAP_X),
                         "map the common picture") < 0
            || vision_check(vxUnmapImagePatch(picture->image, map),
                            "unmap the common picture") < 0) {
            return -1;
        }
        planes[i] = data;
    }
    if (layout[0].stride_y != layout[1].stride_y) {
        fprintf(stderr, "ISP: the planes of a picture differ in stride\n");
        return -1;
    }
    picture->buffer = (struct isp_buffer){
        .data = planes[0],
        .fd = -1,
        .stride = (size_t)layout[0].stride_y,
        .uv_offset = (size_t)(planes[1] - planes[0]),
    };
    picture->buffer.size = picture->buffer.uv_offset
                           + picture->buffer.stride * (size_t)height / 2;
    if (vision_find_descriptor(&picture->buffer) < 0) {
        return -1;
    }
    return vision_make_black(&picture->buffer);
}

static int create_picture(struct mosaic *mosaic, struct picture *picture,
                          int width, int height)
{
    picture->image = vxCreateImage(mosaic->context, (vx_uint32)width,
                                   (vx_uint32)height, VX_DF_IMAGE_NV12);
    if (vision_check_object(picture->image, "the common picture") < 0) {
        return -1;
    }
    picture->graph = vxCreateGraph(mosaic->context);
    if (vision_check_object(picture->graph, "the graph of the scaler") < 0) {
        return -1;
    }
    return find_buffer(picture, width, height);
}

struct mosaic *mosaic_open(int width, int height)
{
    tivx_vpac_msc_coefficients_t coefficients;
    struct mosaic *mosaic = calloc(1, sizeof(*mosaic));

    if (mosaic == NULL) {
        perror("ISP");
        return NULL;
    }
    mosaic->context = vision_open();
    if (mosaic->context == NULL) {
        goto error;
    }
    tivx_vpac_msc_coefficients_params_init(
        &coefficients, TIVX_VPAC_MSC_INTERPOLATION_GAUSSIAN_32_PHASE);
    mosaic->coefficients = vxCreateUserDataObject(
        mosaic->context, "tivx_vpac_msc_coefficients_t", sizeof(coefficients),
        &coefficients);
    if (vision_check_object(mosaic->coefficients,
                            "the filter of the scaler") < 0) {
        goto error;
    }
    for (int i = 0; i < ISP_PICTURES; i++) {
        if (create_picture(mosaic, &mosaic->pictures[i], width, height) < 0) {
            goto error;
        }
    }
    return mosaic;

error:
    mosaic_close(mosaic);
    return NULL;
}

static void close_picture(struct picture *picture)
{
    for (int i = 0; i < MOSAIC_TILES; i++) {
        if (picture->nodes[i] != NULL) {
            vxReleaseNode(&picture->nodes[i]);
        }
    }
    if (picture->graph != NULL) {
        vxReleaseGraph(&picture->graph);
    }
    for (int i = 0; i < MOSAIC_TILES; i++) {
        if (picture->tiles[i] != NULL) {
            vxReleaseImage(&picture->tiles[i]);
        }
    }
    if (picture->image != NULL) {
        vxReleaseImage(&picture->image);
    }
}

void mosaic_close(struct mosaic *mosaic)
{
    if (mosaic == NULL) {
        return;
    }
    for (int i = 0; i < ISP_PICTURES; i++) {
        close_picture(&mosaic->pictures[i]);
    }
    for (int i = 0; i < MOSAIC_TILES; i++) {
        if (mosaic->crops[i] != NULL) {
            vxReleaseUserDataObject(&mosaic->crops[i]);
        }
    }
    if (mosaic->coefficients != NULL) {
        vxReleaseUserDataObject(&mosaic->coefficients);
    }
    if (mosaic->context != NULL) {
        vision_close();
    }
    free(mosaic);
}

static int add_tile(struct picture *picture, int tile, const struct isp *isp,
                    const struct display_area *target)
{
    static const char *const scalers[MOSAIC_TILES] = {
        TIVX_TARGET_VPAC_MSC1, TIVX_TARGET_VPAC_MSC2,
    };
    vx_rectangle_t area = {
        (vx_uint32)target->x, (vx_uint32)target->y,
        (vx_uint32)(target->x + target->width),
        (vx_uint32)(target->y + target->height),
    };

    picture->tiles[tile] = vxCreateImageFromROI(picture->image, &area);
    if (vision_check_object(picture->tiles[tile],
                            "a part of the common picture") < 0) {
        return -1;
    }
    picture->nodes[tile] = tivxVpacMscScaleNode(
        picture->graph, vision_picture(isp), picture->tiles[tile], NULL, NULL,
        NULL, NULL);
    if (vision_check_object(picture->nodes[tile], "the scaler node") < 0) {
        return -1;
    }
    return vision_check(vxSetNodeTarget(picture->nodes[tile],
                                        VX_TARGET_STRING, scalers[tile]),
                        "select the scaler");
}

int mosaic_add(struct mosaic *mosaic, const struct isp *isp,
               const struct display_area *source,
               const struct display_area *target)
{
    tivx_vpac_msc_crop_params_t crop = {
        .crop_start_x = (uint32_t)source->x,
        .crop_start_y = (uint32_t)source->y,
        .crop_width = (uint32_t)source->width,
        .crop_height = (uint32_t)source->height,
    };
    int tile = mosaic->count;

    if (tile == MOSAIC_TILES) {
        fprintf(stderr, "ISP: too many pictures for the scaler\n");
        return -1;
    }
    mosaic->crops[tile] = vxCreateUserDataObject(
        mosaic->context, "tivx_vpac_msc_crop_params_t", sizeof(crop), &crop);
    if (vision_check_object(mosaic->crops[tile], "the part to scale") < 0) {
        return -1;
    }
    for (int i = 0; i < ISP_PICTURES; i++) {
        if (add_tile(&mosaic->pictures[i], tile, isp, target) < 0) {
            return -1;
        }
    }
    mosaic->count++;
    return 0;
}

static int send(vx_node node, vx_enum command, vx_user_data_object data,
                const char *what)
{
    vx_reference reference = (vx_reference)data;

    return vision_check(tivxNodeSendCommand(node, 0, (uint32_t)command,
                                            &reference, 1), what);
}

/* A node takes commands only in a checked graph */
int mosaic_start(struct mosaic *mosaic)
{
    for (int i = 0; i < ISP_PICTURES; i++) {
        struct picture *picture = &mosaic->pictures[i];

        if (vision_check(vxVerifyGraph(picture->graph),
                         "verify the graph of the scaler") < 0) {
            return -1;
        }
        for (int j = 0; j < mosaic->count; j++) {
            if (send(picture->nodes[j], TIVX_VPAC_MSC_CMD_SET_COEFF,
                     mosaic->coefficients, "set the filter") < 0
                || send(picture->nodes[j], TIVX_VPAC_MSC_CMD_SET_CROP_PARAMS,
                        mosaic->crops[j], "set the part to scale") < 0) {
                return -1;
            }
        }
    }
    return 0;
}

int mosaic_compose(struct mosaic *mosaic, unsigned int picture)
{
    return vision_check(vxProcessGraph(mosaic->pictures[picture].graph),
                        "scale the pictures");
}

const struct isp_buffer *mosaic_picture(const struct mosaic *mosaic,
                                        unsigned int index)
{
    return &mosaic->pictures[index].buffer;
}
