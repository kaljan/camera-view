/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    mosaic.c
 * @brief   The pictures of several cameras in one, scaled by the hardware
 *
 * The scaler (MSC) is a part of the VPAC, as the ISP. It has two halves that
 * work at the same time, one for each tile. It writes at once into the picture
 * for the display: each tile is an image in a part of its memory.
 *
 * Some tiles need a second pass, from a picture between: those that are smaller
 * than the scaler can make them at once, and those that lie above another one,
 * because they must be written after it. The first pass of a tile above is done
 * beside that of the other tile, so only the short second one takes more time.
 */
#include "mosaic.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <TI/tivx.h>
#include <TI/hwa_kernels.h>
#include <TI/hwa_vpac_msc.h>

#include "vision.h"

#define MAX_REDUCTION   4       /* of the scaler in one pass */

struct picture {
    vx_image image;
    vx_graph graph;
    vx_image tiles[MOSAIC_TILES];
    vx_node nodes[MOSAIC_TILES];
    vx_graph second_graph;          /* or NULL */
    vx_node second_nodes[MOSAIC_TILES];     /* NULL: one pass is enough */
    struct isp_buffer buffer;
};

struct mosaic {
    vx_context context;             /* NULL: the library is not in use */
    vx_user_data_object smooth;     /* filter to make a picture smaller */
    vx_user_data_object exact;      /* filter to copy a picture */
    vx_image between[MOSAIC_TILES]; /* after the first pass, or NULL */
    bool final_size[MOSAIC_TILES];  /* of the picture between */
    vx_user_data_object crops[MOSAIC_TILES];
    int count;
    struct picture pictures[ISP_PICTURES];
};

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
    /* The memory still belongs to the image: only look where it is */
    if (vision_find_planes(picture->image, (vx_uint32)width, (vx_uint32)height,
                           &picture->buffer) < 0
        || vision_find_descriptor(&picture->buffer) < 0) {
        return -1;
    }
    return vision_make_black(&picture->buffer);
}

static vx_user_data_object create_filter(vx_context context,
                                         vx_enum interpolation)
{
    tivx_vpac_msc_coefficients_t coefficients;

    tivx_vpac_msc_coefficients_params_init(&coefficients, interpolation);
    return vxCreateUserDataObject(context, "tivx_vpac_msc_coefficients_t",
                                  sizeof(coefficients), &coefficients);
}

struct mosaic *mosaic_open(int width, int height)
{
    struct mosaic *mosaic = calloc(1, sizeof(*mosaic));

    if (mosaic == NULL) {
        perror("ISP");
        return NULL;
    }
    mosaic->context = vision_open();
    if (mosaic->context == NULL) {
        goto error;
    }
    mosaic->smooth = create_filter(
        mosaic->context, TIVX_VPAC_MSC_INTERPOLATION_GAUSSIAN_32_PHASE);
    mosaic->exact = create_filter(mosaic->context, VX_INTERPOLATION_BILINEAR);
    if (vision_check_object(mosaic->smooth, "the filter of the scaler") < 0
        || vision_check_object(mosaic->exact, "the filter to copy") < 0) {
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
        if (picture->second_nodes[i] != NULL) {
            vxReleaseNode(&picture->second_nodes[i]);
        }
        if (picture->nodes[i] != NULL) {
            vxReleaseNode(&picture->nodes[i]);
        }
    }
    if (picture->second_graph != NULL) {
        vxReleaseGraph(&picture->second_graph);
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
        if (mosaic->between[i] != NULL) {
            vxReleaseImage(&mosaic->between[i]);
        }
    }
    if (mosaic->exact != NULL) {
        vxReleaseUserDataObject(&mosaic->exact);
    }
    if (mosaic->smooth != NULL) {
        vxReleaseUserDataObject(&mosaic->smooth);
    }
    if (mosaic->context != NULL) {
        vision_close();
    }
    free(mosaic);
}

static vx_node create_node(vx_graph graph, vx_image input, vx_image output,
                           int tile)
{
    static const char *const scalers[MOSAIC_TILES] = {
        TIVX_TARGET_VPAC_MSC1, TIVX_TARGET_VPAC_MSC2,
    };
    vx_node node = tivxVpacMscScaleNode(graph, input, output, NULL, NULL, NULL,
                                        NULL);

    if (vision_check_object(node, "the scaler node") < 0
        || vision_check(vxSetNodeTarget(node, VX_TARGET_STRING, scalers[tile]),
                        "select the scaler") < 0) {
        return NULL;
    }
    return node;
}

/* The area of a picture as an image */
static int create_tile(struct picture *picture, int tile,
                       const struct display_area *target)
{
    vx_rectangle_t area = {
        (vx_uint32)target->x, (vx_uint32)target->y,
        (vx_uint32)(target->x + target->width),
        (vx_uint32)(target->y + target->height),
    };

    picture->tiles[tile] = vxCreateImageFromROI(picture->image, &area);
    return vision_check_object(picture->tiles[tile],
                               "a part of the common picture");
}

static int create_crop(struct mosaic *mosaic, int tile,
                       const struct display_area *source)
{
    tivx_vpac_msc_crop_params_t crop = {
        .crop_start_x = (uint32_t)source->x,
        .crop_start_y = (uint32_t)source->y,
        .crop_width = (uint32_t)source->width,
        .crop_height = (uint32_t)source->height,
    };

    mosaic->crops[tile] = vxCreateUserDataObject(
        mosaic->context, "tivx_vpac_msc_crop_params_t", sizeof(crop), &crop);
    return vision_check_object(mosaic->crops[tile], "the part to scale");
}

/* What the first pass makes of it: the final size, if the scaler can do that */
static int first_size(int source, int target)
{
    int smallest = (source + MAX_REDUCTION - 1) / MAX_REDUCTION;

    smallest = (smallest + 1) & ~1;
    return target > smallest ? target : smallest;
}

static int create_between(struct mosaic *mosaic, int tile,
                          const struct display_area *source,
                          const struct display_area *target, bool above)
{
    int width = first_size(source->width, target->width);
    int height = first_size(source->height, target->height);

    mosaic->final_size[tile] = width == target->width
                               && height == target->height;
    if (mosaic->final_size[tile] && !above) {
        return 0;
    }
    mosaic->between[tile] = vxCreateImage(mosaic->context, (vx_uint32)width,
                                          (vx_uint32)height,
                                          VX_DF_IMAGE_NV12);
    return vision_check_object(mosaic->between[tile],
                               "the picture between the passes");
}

static int add_nodes(struct mosaic *mosaic, struct picture *picture, int tile,
                     const struct isp *isp)
{
    vx_image between = mosaic->between[tile];

    picture->nodes[tile] = create_node(
        picture->graph, vision_picture(isp),
        between != NULL ? between : picture->tiles[tile], tile);
    if (picture->nodes[tile] == NULL) {
        return -1;
    }
    if (between == NULL) {
        return 0;
    }
    if (picture->second_graph == NULL) {
        picture->second_graph = vxCreateGraph(mosaic->context);
        if (vision_check_object(picture->second_graph,
                                "the graph of the second pass") < 0) {
            return -1;
        }
    }
    picture->second_nodes[tile] = create_node(picture->second_graph, between,
                                              picture->tiles[tile], tile);
    return picture->second_nodes[tile] == NULL ? -1 : 0;
}

int mosaic_add(struct mosaic *mosaic, const struct isp *isp,
               const struct display_area *source,
               const struct display_area *target, bool above)
{
    int tile = mosaic->count;

    if (tile == MOSAIC_TILES) {
        fprintf(stderr, "ISP: too many pictures for the scaler\n");
        return -1;
    }
    if (create_crop(mosaic, tile, source) < 0
        || create_between(mosaic, tile, source, target, above) < 0) {
        return -1;
    }
    for (int i = 0; i < ISP_PICTURES; i++) {
        if (create_tile(&mosaic->pictures[i], tile, target) < 0
            || add_nodes(mosaic, &mosaic->pictures[i], tile, isp) < 0) {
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

static int start_second_pass(const struct mosaic *mosaic,
                             const struct picture *picture)
{
    if (vision_check(vxVerifyGraph(picture->second_graph),
                     "verify the graph of the second pass") < 0) {
        return -1;
    }
    for (int i = 0; i < mosaic->count; i++) {
        if (picture->second_nodes[i] != NULL
            && send(picture->second_nodes[i], TIVX_VPAC_MSC_CMD_SET_COEFF,
                    mosaic->final_size[i] ? mosaic->exact : mosaic->smooth,
                    "set the filter of the second pass") < 0) {
            return -1;
        }
    }
    return 0;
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
                     mosaic->smooth, "set the filter") < 0
                || send(picture->nodes[j], TIVX_VPAC_MSC_CMD_SET_CROP_PARAMS,
                        mosaic->crops[j], "set the part to scale") < 0) {
                return -1;
            }
        }
        if (picture->second_graph != NULL
            && start_second_pass(mosaic, picture) < 0) {
            return -1;
        }
    }
    return 0;
}

int mosaic_compose(struct mosaic *mosaic, unsigned int index)
{
    const struct picture *picture = &mosaic->pictures[index];

    if (vision_check(vxProcessGraph(picture->graph),
                     "scale the pictures") < 0) {
        return -1;
    }
    if (picture->second_graph == NULL) {
        return 0;
    }
    return vision_check(vxProcessGraph(picture->second_graph),
                        "scale the pictures again");
}

const struct isp_buffer *mosaic_picture(const struct mosaic *mosaic,
                                        unsigned int index)
{
    return &mosaic->pictures[index].buffer;
}
