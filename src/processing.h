/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    processing.h
 * @brief   From the frames of one camera to its picture
 */
#ifndef PROCESSING_H
#define PROCESSING_H

#include <stdbool.h>
#include <stdint.h>

#include "camera.h"
#include "converter.h"
#include "exposure.h"
#include "focus.h"

#define PROCESSING_STEP     5       /* frames between steps of the automatics */

/* What the user wants from the camera */
struct processing_settings {
    double exposure;                /* microseconds; -1: automatic */
    double gain;                    /* factor; -1: automatic */
    int brightness;                 /* percent, for the automatic exposure */
    int focus;                      /* position of the lens; -1: automatic */
    bool sharpness;                 /* measure it for a lens without motor */
};

/* What changes the picture from frame to frame */
struct processing {
    struct converter *converter;    /* NULL before processing_open() */
    struct frame_exposure taken;    /* exposure of the frames */
    double line_seconds;
    struct exposure exposure;
    bool automatic;
    bool light;                     /* the exposure is right */
    struct focus focus;
    struct sharpness sharpness;
    bool by_hand;                   /* show how sharp it is */
    bool sharpness_new;
    unsigned int frames;
};

/* Functions return 0, or -1 after printing the error */

/* Set the first exposure and focus. Without both values it is automatic */
int processing_prepare(struct camera *camera, struct processing *processing,
                       const struct processing_settings *settings);

/*
 * The converter for the camera, and the memory for the frames that both use.
 * Close first the camera, then the converter. The directory has the settings of
 * the hardware, NULL: the usual one.
 */
int processing_open(struct camera *camera, struct processing *processing,
                    const struct converter_ops *ops, const char *directory);

/*
 * Follow the light with the exposure and the white balance, and the distance
 * with the lens. Call for each frame, before its conversion; not each one is
 * measured, because a new exposure is seen only a few frames later.
 */
int processing_adjust(struct camera *camera, struct processing *processing,
                      unsigned int index, const uint16_t *frame);

/* The same without a converter, for a frame of the caller's choice */
int processing_follow(struct camera *camera, struct processing *processing,
                      const uint16_t *frame, bool light, bool focus);

/* Exposure and focus are right */
bool processing_ready(const struct processing *processing);

/* Convert the whole frame; the user of the picture cuts and scales it */
int processing_convert(struct processing *processing, unsigned int index,
                       unsigned int picture, struct converter_result *result);

#endif
