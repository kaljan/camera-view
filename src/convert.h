/**
 * @file    convert.h
 * @brief   Bayer RGGB of 10 bits to XRGB8888 at half the size
 */
#ifndef CONVERT_H
#define CONVERT_H

#include <stddef.h>
#include <stdint.h>

#define CONVERT_LEVELS  1024    /* values of a 10-bit pixel */

struct converter {
    uint8_t gamma[CONVERT_LEVELS];
    uint32_t red[CONVERT_LEVELS];       /* already shifted into place */
    uint32_t green[CONVERT_LEVELS];
    uint32_t blue[CONVERT_LEVELS];
    float red_gain;
    float blue_gain;
};

void convert_init(struct converter *converter);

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
