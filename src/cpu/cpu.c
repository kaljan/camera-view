/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    cpu.c
 * @brief   Conversion on the processor, for any board
 */
#include "cpu.h"

#include <stdint.h>
#include <stdlib.h>

#include "convert.h"
#include "message.h"

#define BALANCE_STEP    5       /* frames between steps of the white balance */

struct cpu {
    struct converter base;
    struct convert convert;
    struct area part;           /* of the pictures, the rest stays black */
    int raw_width;
    int raw_height;
    unsigned int frames;
};

static void cpu_close(struct converter *converter)
{
    for (int i = 0; i < CONVERTER_PICTURES; i++) {
        buffer_free(&converter->pictures[i]);
    }
    free(converter);
}

static struct converter *cpu_open(const struct converter_settings *settings)
{
    struct cpu *cpu = calloc(1, sizeof(*cpu));
    struct converter *base;

    if (cpu == NULL) {
        message_errno("Conversion");
        return NULL;
    }
    base = &cpu->base;
    base->ops = &cpu_converter;
    base->format = PICTURE_XRGB;
    base->width = settings->width / 2;
    base->height = settings->height / 2;
    cpu->raw_width = settings->width;
    cpu->raw_height = settings->height;
    cpu->part = (struct area){ 0, 0, base->width, base->height };
    convert_init(&cpu->convert, settings->blue_first);

    for (int i = 0; i < CONVERTER_PICTURES; i++) {
        if (buffer_allocate(&base->pictures[i],
                            (size_t)base->width * sizeof(uint32_t),
                            base->height) < 0) {
            cpu_close(base);
            return NULL;
        }
    }
    return base;
}

static void convert_part(struct cpu *cpu, const struct buffer *raw,
                         const struct buffer *picture)
{
    const struct area *part = &cpu->part;
    const uint16_t *frame = raw->data;
    uint32_t *pixels = picture->data;

    if (cpu->frames++ % BALANCE_STEP == 0) {
        convert_balance(&cpu->convert, frame, raw->stride, cpu->raw_width,
                        cpu->raw_height);
    }
    convert_frame(&cpu->convert,
                  frame + 2 * (size_t)part->y * raw->stride / sizeof(*frame)
                      + 2 * (size_t)part->x,
                  raw->stride,
                  pixels + (size_t)part->y * picture->stride / sizeof(*pixels)
                      + part->x,
                  picture->stride, part->width, part->height);
}

static int cpu_process(struct converter *converter, unsigned int raw,
                       unsigned int picture,
                       const struct frame_exposure *exposure,
                       struct converter_result *result)
{
    const struct buffer *input = &converter->raw[raw];
    const struct buffer *output = &converter->pictures[picture];

    (void)exposure;
    (void)result;
    if (buffer_begin_cpu(input) < 0) {
        return -1;
    }
    if (buffer_begin_cpu(output) < 0) {
        buffer_end_cpu(input);
        return -1;
    }
    convert_part((struct cpu *)converter, input, output);
    return buffer_end_cpu(output) < 0 || buffer_end_cpu(input) < 0 ? -1 : 0;
}

static void cpu_limit(struct converter *converter, const struct area *part)
{
    ((struct cpu *)converter)->part = *part;
}

const struct converter_ops cpu_converter = {
    .name = "cpu",
    .scalable = false,
    .open = cpu_open,
    .close = cpu_close,
    .process = cpu_process,
    .limit = cpu_limit,
    .mosaic = &cpu_mosaic,
};
