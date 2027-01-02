/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    options.h
 * @brief   Arguments of the program
 */
#ifndef OPTIONS_H
#define OPTIONS_H

#include <stdbool.h>

#include <rawcam.h>

#include "vhs.h"

#define PROGRAM             "camera-view"
#define ANY_CONNECTOR       -1

struct options {
    struct rawcam_settings camera;  /* its connector: also ANY_CONNECTOR */
    int passes;         /* of the frame to convert */
    const char *save;   /* file for a raw frame, or NULL */
    const char *output; /* file for the converted camera.file, or NULL */
    enum vhs_standard vhs;
    bool list;          /* only show the cameras */
    bool isp;
    bool fit;           /* the whole frame, not the whole screen */
    bool both;          /* two cameras, side by side without a window */
    struct rawcam_area window; /* for the second one; width 0: none */
    bool statistics;    /* on the picture */
    bool verbose;
};

/* Fills the options. 0: go on, 1: help was shown, -1: wrong arguments */
int options_parse(int argc, char **argv, struct options *options);

#endif
