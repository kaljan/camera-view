/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    options.h
 * @brief   Arguments of the program
 */
#ifndef OPTIONS_H
#define OPTIONS_H

#include <stdbool.h>

#include "area.h"
#include "converter.h"
#include "processing.h"
#include "vhs.h"

#define PROGRAM             "camera-view"
#define ANY_CONNECTOR       -1

struct options {
    double exposure;    /* microseconds; -1: automatic, also for the gain */
    double gain;        /* factor */
    int connector;      /* of the camera, or ANY_CONNECTOR */
    int brightness;     /* percent, for the automatic exposure */
    int focus;          /* position of the lens; -1: automatic */
    int passes;         /* of the frame to convert */
    const char *settings;   /* directory with those of the ISP, or NULL */
    const char *save;   /* file for a raw frame, or NULL */
    const char *input;  /* files to convert, or NULL */
    const char *output;
    enum vhs_standard vhs;
    bool list;          /* only show the cameras */
    bool isp;
    bool fit;           /* the whole frame, not the whole screen */
    bool both;          /* two cameras, side by side without a window */
    struct area window; /* for the second one; width 0: none */
    bool statistics;    /* on the picture */
    bool turned;
    bool verbose;
};

/* 0: go on, 1: help was shown, -1: wrong arguments */
int options_parse(int argc, char **argv, struct options *options);

/* The same for the modules that do not know the options */
const struct converter_ops *options_converter(const struct options *options);
struct processing_settings options_processing(const struct options *options);

#endif
