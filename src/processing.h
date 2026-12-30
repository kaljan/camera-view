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
#include "convert.h"
#include "display.h"
#include "exposure.h"
#include "focus.h"
#include "isp.h"
#include "options.h"
#include "statistics.h"

#define PROCESSING_STEP     5       /* frames between steps of the automatics */

/* What changes the picture from frame to frame */
struct processing {
    struct converter converter;
    struct isp *isp;                /* NULL: the converter is used */
    struct isp_exposure taken;      /* exposure of the frames, for the ISP */
    struct display_area source;     /* the part of the frame to show */
    struct display_area target;     /* its place on the screen */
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

/*
 * Fill an area of the screen or fit into it, but never enlarge. The CPU makes
 * one pixel of a cell of 2x2, and that picture cannot be scaled.
 */
void processing_place(const struct camera *camera,
                      const struct display_area *screen, bool fit,
                      struct processing *processing);

/* Functions return 0, or -1 after printing the error */

/* Set the first exposure: automatic, or as in the options */
int processing_prepare(struct camera *camera, struct processing *processing,
                       const struct options *options);

/*
 * Follow the light with the exposure and the white balance, and the distance
 * with the lens. Call for each frame, before its conversion; not each one is
 * measured, because a new exposure is seen only a few frames later.
 */
int processing_adjust(struct camera *camera, struct processing *processing,
                      unsigned int index, const uint16_t *frame);

/* The same without the ISP, for a frame of the caller's choice */
int processing_follow(struct camera *camera, struct processing *processing,
                      const uint16_t *frame, bool light, bool focus);

/* Exposure and focus are right */
bool processing_ready(const struct processing *processing);

/* Convert a frame on the CPU into its place in the buffer of the screen */
void processing_convert(const struct camera *camera,
                        const struct processing *processing,
                        const uint16_t *frame, struct display_buffer *buffer);

/*
 * The same with the ISP: the whole frame, somebody else cuts and scales it. All
 * devices work in the same memory, so the CPU does not touch the pixels.
 */
int processing_convert_isp(const struct processing *processing,
                           struct statistics *statistics, unsigned int index,
                           unsigned int picture);

/* What the ISP needs for a sensor; valid until the next call */
const struct isp_sensor *processing_settings(const struct sensor *sensor,
                                             const char *name,
                                             const struct options *options);

#endif
