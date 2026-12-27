/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    exposure.h
 * @brief   Automatic exposure and gain of the camera
 */
#ifndef EXPOSURE_H
#define EXPOSURE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct exposure {
    float target;           /* wanted brightness, 0-1 */
    float total;            /* exposure in lines multiplied by the gain */
    int min_lines;
    int max_lines;
    int flicker_lines;      /* period of mains light; 0: do not care */
    int lines;              /* to be set in the sensor */
    int gain;               /* the same: gain code of the IMX219, 0-232 */
};

/* The IMX219 amplifies 256 / (256 - code) times */
float exposure_gain_factor(int code);
int exposure_gain_code(float factor);

/* line_seconds: time of a sensor line; target: 0-1 */
void exposure_init(struct exposure *exposure, float target, int min_lines,
                   int max_lines, double line_seconds);

/* Brightness of a raw RGGB or BGGR frame of 10 bits as the eye sees it, 0-1 */
float exposure_measure(const uint16_t *raw, size_t stride, int width,
                       int height);

/* Follow the measured brightness; true: lines or gain have changed */
bool exposure_update(struct exposure *exposure, float brightness);

#endif
