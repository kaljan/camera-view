/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    frame.h
 * @brief   Single frames in files, without the display
 */
#ifndef FRAME_H
#define FRAME_H

#include <stddef.h>
#include <stdint.h>

#include "converter.h"

/* Functions return 0, or -1 after printing the error */

/* Write a raw frame without the gaps between its lines (stride: bytes) */
int frame_save(const char *path, const uint16_t *raw, size_t stride,
               int width, int height);

/*
 * Convert a file with a raw frame to a file with an NV12 picture.
 * The frame is processed several times, because the white balance of each pass
 * comes from the statistics of the pass before. The same frame always gives
 * the same picture, which makes this a test of the ISP.
 */
int frame_convert(const struct converter_ops *ops,
                  const struct converter_settings *settings, const char *input,
                  const char *output, const struct frame_exposure *exposure,
                  int passes);

#endif
