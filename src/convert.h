/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    convert.h
 * @brief   Bayer RGGB or BGGR of 10 bits to XRGB8888 at half the size
 */
#ifndef CONVERT_H
#define CONVERT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CONVERT_LEVELS  1024    /* values of a 10-bit pixel */

struct converter {
    uint8_t gamma[CONVERT_LEVELS];
    /* First and last pixel of a cell: red and blue, or the other way round */
    bool blue_first;
    uint32_t first[CONVERT_LEVELS];     /* already shifted into place */
    uint32_t green[CONVERT_LEVELS];
    uint32_t last[CONVERT_LEVELS];
    float first_gain;
    float last_gain;
};

void convert_init(struct converter *converter, bool blue_first);

/* Follow the white balance of a frame, slowly; stride in bytes */
void convert_balance(struct converter *converter, const uint16_t *raw,
                     size_t stride, int width, int height);

/*
 * Each 2x2 cell of the sensor becomes one pixel. The width and the height are
 * those of the output, the strides are in bytes.
 */
void convert_frame(const struct converter *converter, const uint16_t *raw,
                   size_t raw_stride, uint32_t *output, size_t output_stride,
                   int width, int height);

#endif
