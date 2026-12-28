/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    exposure.c
 * @brief   Automatic exposure and gain of the camera
 *
 * A longer exposure gives less noise than a higher gain, so the gain rises
 * only when the exposure cannot. Lamps on 50 Hz mains flicker 100 times a
 * second: an exposure of whole periods has no dark stripes. Only in bright
 * light the exposure must be shorter than one period.
 */
#include "camera.h"
#include "exposure.h"

#include <math.h>

#define FLICKER_SECONDS 0.010
#define WHITE_LEVEL     1023
#define SAMPLE_STEP     16      /* pixels between the samples, even */
#define GAMMA           2.2f
#define GAIN_CODE_MAX   232     /* 10.7 times */
#define TOLERANCE       0.03f   /* brightness that is close enough */
#define DARKEST         0.02f
#define SPEED           0.5f    /* part of the difference made up at once */

float exposure_gain_factor(int code)
{
    return 256.0f / (256.0f - (float)code);
}

int exposure_gain_code(float factor)
{
    int code = (int)(256.0f - 256.0f / factor + 0.5f);

    if (code < 0) {
        return 0;
    }
    return code > GAIN_CODE_MAX ? GAIN_CODE_MAX : code;
}

/* Divide the total between the exposure and the gain */
static void divide(struct exposure *exposure)
{
    int lines = (int)(exposure->total + 0.5f);
    int period = exposure->flicker_lines;

    if (lines > exposure->max_lines) {
        lines = exposure->max_lines;
    }
    if (period > 0 && lines >= period) {
        lines -= lines % period;
    }
    if (lines < exposure->min_lines) {
        lines = exposure->min_lines;
    }
    exposure->lines = lines;
    exposure->gain = exposure_gain_code(exposure->total / (float)lines);
}

void exposure_init(struct exposure *exposure, float target, int min_lines,
                   int max_lines, double line_seconds)
{
    *exposure = (struct exposure){
        .target = target,
        .total = (float)max_lines,
        .min_lines = min_lines,
        .max_lines = max_lines,
    };
    if (line_seconds > 0.0) {
        exposure->flicker_lines = (int)(FLICKER_SECONDS / line_seconds + 0.5);
    }
    divide(exposure);
}

/*
 * The average is taken after the gamma: a lamp in the picture then counts
 * less and does not make everything else dark.
 */
float exposure_measure(const uint16_t *raw, size_t stride, int width,
                       int height)
{
    float sum = 0.0f;
    int count = 0;

    for (int y = 0; y + 1 < height; y += SAMPLE_STEP) {
        const uint16_t *line = raw + (size_t)y * stride / sizeof(*raw);

        for (int x = 0; x + 1 < width; x += SAMPLE_STEP) {
            int green = line[x + 1] - CAMERA_BLACK_LEVEL;

            if (green > 0) {
                sum += powf((float)green / (WHITE_LEVEL - CAMERA_BLACK_LEVEL),
                            1.0f / GAMMA);
            }
            count++;
        }
    }
    return count > 0 ? sum / (float)count : 0.0f;
}

bool exposure_update(struct exposure *exposure, float brightness)
{
    int lines = exposure->lines;
    int gain = exposure->gain;
    float max = (float)exposure->max_lines
                * exposure_gain_factor(GAIN_CODE_MAX);

    if (fabsf(brightness - exposure->target) <= TOLERANCE) {
        return false;
    }
    if (brightness < DARKEST) {
        brightness = DARKEST;
    }
    exposure->total *= powf(exposure->target / brightness, GAMMA * SPEED);
    if (exposure->total > max) {
        exposure->total = max;
    } else if (exposure->total < (float)exposure->min_lines) {
        exposure->total = (float)exposure->min_lines;
    }
    divide(exposure);
    return exposure->lines != lines || exposure->gain != gain;
}
