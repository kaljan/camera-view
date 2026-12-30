/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    focus.h
 * @brief   Automatic focus by the contrast in the middle of the frame
 */
#ifndef FOCUS_H
#define FOCUS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "sensor.h"

#define FOCUS_MAX       1023    /* positions of the lens; larger is nearer */
#define FOCUS_STEPS     32      /* places of a search at most */

enum focus_state {
    FOCUS_FIXED,                /* nothing to do */
    FOCUS_WAIT,                 /* for the right exposure */
    FOCUS_SEARCH,
    FOCUS_SETTLE,               /* the lens moves to the best place */
    FOCUS_WATCH,                /* sharp, until the picture changes */
};

struct focus {
    enum focus_state state;
    int far;                    /* limits of the search */
    int near;
    int position;               /* to be set in the lens */
    int before;                 /* position before the search */
    int frames;                 /* since the last measurement */
    int interval;               /* frames until the next one */
    float contrast[FOCUS_STEPS];
    int count;
    int best;                   /* index of the highest contrast */
    float reference;            /* contrast of the sharp picture */
    float previous;
    int changed;                /* measurements with another contrast */
};

/* Contrast for a lens that is turned by hand */
struct sharpness {
    float now;
    float best;                 /* since the start */
};

/* Search when the exposure is right; the lens is at the position now */
void focus_init(struct focus *focus, const struct sensor *sensor,
                int position);

/* Do not change the exposure: the contrasts are being compared */
bool focus_searching(const struct focus *focus);

/* Call for each frame; true: measure this one and call focus_update() */
bool focus_due(struct focus *focus);

/* Contrast of a raw RGGB or BGGR frame of 10 bits, independent of its light */
float focus_measure(const uint16_t *raw, size_t stride, int width, int height);

/* light: the exposure is right. true: the position has changed */
bool focus_update(struct focus *focus, float contrast, bool light);

#endif
