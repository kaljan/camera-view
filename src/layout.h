/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    layout.h
 * @brief   Where the pictures of the cameras are on the screen
 */
#ifndef LAYOUT_H
#define LAYOUT_H

#include <stdbool.h>

#include <rawcam.h>

#define LAYOUT_VIEWS    2
#define LAYOUT_BARS     4

struct layout_settings {
    int width;                      /* of the screen */
    int height;
    int count;                      /* of the views */
    struct rawcam_area window;      /* for the second view; width 0: none */
    bool narrow;                    /* use only 4:3 in the middle */
};

struct layout {
    struct rawcam_area all;         /* the part of the screen in use */
    struct rawcam_area views[LAYOUT_VIEWS]; /* the later ones are above */
    int count;
    bool window;
};

/*
 * Side by side, or the second view in a window above the first one. Returns 0,
 * or -1 after printing the error.
 */
int layout_make(struct layout *layout, const struct layout_settings *settings);

/*
 * What is left of an area around the used part of it: above, below, left and
 * right. Bars may be empty.
 */
void layout_bars(const struct rawcam_area *all, const struct rawcam_area *used,
                 struct rawcam_area bars[LAYOUT_BARS]);

#endif
