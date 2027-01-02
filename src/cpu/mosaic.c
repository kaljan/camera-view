/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    mosaic.c
 * @brief   The pictures of several cameras in one, copied by the processor
 */
#include "cpu.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "message.h"

struct tile {
    const struct converter *converter;
    struct area source;
    struct area target;
};

struct cpu_mosaic {
    struct mosaic base;
    struct tile tiles[MOSAIC_TILES];    /* the later ones are above */
    int count;
};

static void close_mosaic(struct mosaic *mosaic)
{
    for (int i = 0; i < CONVERTER_PICTURES; i++) {
        buffer_free(&mosaic->pictures[i]);
    }
    free(mosaic);
}

static struct mosaic *open_mosaic(int width, int height)
{
    struct cpu_mosaic *mosaic = calloc(1, sizeof(*mosaic));

    if (mosaic == NULL) {
        message_errno("Common picture");
        return NULL;
    }
    mosaic->base.ops = &cpu_mosaic;
    mosaic->base.format = PICTURE_XRGB;
    for (int i = 0; i < CONVERTER_PICTURES; i++) {
        if (buffer_allocate(&mosaic->base.pictures[i],
                            (size_t)width * sizeof(uint32_t), height) < 0) {
            close_mosaic(&mosaic->base);
            return NULL;
        }
    }
    return &mosaic->base;
}

static int add_tile(struct mosaic *base, const struct converter *converter,
                    const struct area *source, const struct area *target,
                    bool above)
{
    struct cpu_mosaic *mosaic = (struct cpu_mosaic *)base;

    (void)above;
    if (mosaic->count == MOSAIC_TILES) {
        message_error("Too many pictures for the common one");
        return -1;
    }
    if (source->width != target->width || source->height != target->height) {
        message_error("The processor does not scale pictures");
        return -1;
    }
    mosaic->tiles[mosaic->count++] = (struct tile){
        converter, *source, *target,
    };
    return 0;
}

static uint8_t *find_pixel(const struct buffer *buffer, int x, int y)
{
    return (uint8_t *)buffer->data + (size_t)y * buffer->stride
           + (size_t)x * sizeof(uint32_t);
}

static int copy_tile(const struct tile *tile, const struct buffer *output)
{
    const struct buffer *input =
        &tile->converter->pictures[tile->converter->last];

    if (buffer_begin_cpu(input) < 0) {
        return -1;
    }
    for (int y = 0; y < tile->target.height; y++) {
        memcpy(find_pixel(output, tile->target.x, tile->target.y + y),
               find_pixel(input, tile->source.x, tile->source.y + y),
               (size_t)tile->target.width * sizeof(uint32_t));
    }
    return buffer_end_cpu(input);
}

static int compose(struct mosaic *base, unsigned int picture)
{
    const struct cpu_mosaic *mosaic = (const struct cpu_mosaic *)base;
    const struct buffer *output = &base->pictures[picture];
    int result = 0;

    if (buffer_begin_cpu(output) < 0) {
        return -1;
    }
    for (int i = 0; result == 0 && i < mosaic->count; i++) {
        result = copy_tile(&mosaic->tiles[i], output);
    }
    return buffer_end_cpu(output) < 0 ? -1 : result;
}

const struct mosaic_ops cpu_mosaic = {
    .open = open_mosaic,
    .close = close_mosaic,
    .add = add_tile,
    .compose = compose,
};
