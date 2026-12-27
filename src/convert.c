/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    convert.c
 * @brief   Bayer RGGB or BGGR of 10 bits to XRGB8888 at half the size
 */
#include "convert.h"

#include <math.h>

#define BLACK_LEVEL     64      /* what the IMX219 gives without light */
#define SATURATED       1000
#define LEVEL_MASK      (CONVERT_LEVELS - 1)
#define SAMPLE_STEP     16      /* pixels between the samples, even */
#define SPEED           0.1f    /* part of the difference made up at once */
#define GAIN_MIN        0.5f
#define GAIN_MAX        4.0f

static uint32_t level(const struct converter *converter, int value, float gain)
{
    float scaled = (float)(value - BLACK_LEVEL) * gain * (CONVERT_LEVELS - 1)
                   / (CONVERT_LEVELS - 1 - BLACK_LEVEL);

    if (scaled < 0.0f) {
        scaled = 0.0f;
    } else if (scaled > CONVERT_LEVELS - 1) {
        scaled = CONVERT_LEVELS - 1;
    }
    return converter->gamma[(int)(scaled + 0.5f)];
}

static void make_tables(struct converter *converter)
{
    int first_shift = converter->blue_first ? 0 : 16;
    int last_shift = 16 - first_shift;

    for (int i = 0; i < CONVERT_LEVELS; i++) {
        converter->first[i] = level(converter, i, converter->first_gain)
                              << first_shift;
        converter->green[i] = level(converter, i, 1.0f) << 8;
        converter->last[i] = level(converter, i, converter->last_gain)
                             << last_shift;
    }
}

void convert_init(struct converter *converter, bool blue_first)
{
    converter->blue_first = blue_first;
    for (int i = 0; i < CONVERT_LEVELS; i++) {
        float value = powf((float)i / (CONVERT_LEVELS - 1), 1.0f / 2.2f);

        converter->gamma[i] = (uint8_t)(value * 255.0f + 0.5f);
    }
    converter->first_gain = 1.0f;
    converter->last_gain = 1.0f;
    make_tables(converter);
}

static float follow(float gain, float target)
{
    if (target < GAIN_MIN) {
        target = GAIN_MIN;
    } else if (target > GAIN_MAX) {
        target = GAIN_MAX;
    }
    return gain + (target - gain) * SPEED;
}

/* The average of the picture is taken as grey */
void convert_balance(struct converter *converter, const uint16_t *raw,
                     size_t stride, int width, int height)
{
    int64_t first = 0;
    int64_t green = 0;
    int64_t last = 0;

    for (int y = 0; y + 1 < height; y += SAMPLE_STEP) {
        const uint16_t *line = raw + (size_t)y * stride / sizeof(*raw);
        const uint16_t *next = line + stride / sizeof(*raw);

        for (int x = 0; x + 1 < width; x += SAMPLE_STEP) {
            int f = line[x];
            int g = (line[x + 1] + next[x]) / 2;
            int l = next[x + 1];

            /* A saturated pixel has lost its colour */
            if (f < SATURATED && g < SATURATED && l < SATURATED) {
                first += f - BLACK_LEVEL;
                green += g - BLACK_LEVEL;
                last += l - BLACK_LEVEL;
            }
        }
    }
    /* Too dark to tell */
    if (first <= 0 || green <= 0 || last <= 0) {
        return;
    }
    converter->first_gain = follow(converter->first_gain,
                                 (float)green / (float)first);
    converter->last_gain = follow(converter->last_gain,
                                  (float)green / (float)last);
    make_tables(converter);
}

void convert_frame(const struct converter *converter, const uint16_t *raw,
                   size_t raw_stride, uint32_t *output, size_t output_stride,
                   int width, int height)
{
    raw_stride /= sizeof(*raw);
    output_stride /= sizeof(*output);

    for (int y = 0; y < height; y++) {
        const uint16_t *line = raw + 2 * (size_t)y * raw_stride;
        const uint16_t *next = line + raw_stride;
        uint32_t *pixels = output + (size_t)y * output_stride;

        for (int x = 0; x < width; x++) {
            int green = (line[2 * x + 1] + next[2 * x]) / 2;

            pixels[x] = converter->first[line[2 * x] & LEVEL_MASK]
                        | converter->green[green & LEVEL_MASK]
                        | converter->last[next[2 * x + 1] & LEVEL_MASK];
        }
    }
}
