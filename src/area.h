/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    area.h
 * @brief   Parts of pictures and of the screen
 */
#ifndef AREA_H
#define AREA_H

#include <stdbool.h>

struct area {
    int x;
    int y;
    int width;
    int height;
};

/*
 * The middle of a picture for the middle of a screen: fill it, or fit into it,
 * but never enlarge. A picture that is not scalable keeps its size. All numbers
 * are even, so that the colours of NV12 stay whole.
 */
void area_place(int width, int height, bool scalable, bool fit,
                const struct area *screen, struct area *source,
                struct area *target);

#endif
