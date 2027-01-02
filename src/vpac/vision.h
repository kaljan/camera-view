/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    vision.h
 * @brief   The vision_apps library of TI, for the modules that use the ISP
 */
#ifndef VISION_H
#define VISION_H

#include <TI/tivx.h>

#include "converter.h"

/*
 * Start the library, or use it once more: it can be started only once in a
 * program. NULL after printing the error, else call vision_close().
 */
vx_context vision_open(void);
void vision_close(void);

/* Functions return 0, or -1 after printing the error */
int vision_check(vx_status status, const char *what);
int vision_check_object(void *object, const char *what);

/* Where the data of an NV12 image are, and their layout; no descriptor yet */
int vision_find_planes(vx_image image, vx_uint32 width, vx_uint32 height,
                       struct buffer *buffer);

/* The DMA-BUF of the data of a buffer */
int vision_find_descriptor(struct buffer *buffer);

/* Make a picture black: it may be shown before the first frame */
int vision_make_black(const struct buffer *picture);

/* The picture of the last frame; only for a converter of the VPAC */
vx_image vision_picture(const struct converter *converter);

#endif
