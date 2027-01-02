/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    area.h
 * @brief   Parts of pictures and of the screen
 */
#ifndef AREA_H
#define AREA_H

#include <stdbool.h>

#include <rawcam.h>

/*
 * The middle of a picture for the middle of a screen: fill it, or fit into it,
 * but never enlarge. A picture that is not scalable keeps its size. All numbers
 * are even, so that the colours of NV12 stay whole.
 */
void area_place(int width, int height, bool scalable, bool fit,
                const struct rawcam_area *screen, struct rawcam_area *source,
                struct rawcam_area *target);

/* What both have; width or height 0: nothing */
struct rawcam_area area_common(const struct rawcam_area *a,
                               const struct rawcam_area *b);

#endif
