/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    frame.h
 * @brief   Single frames in files, without the display
 */
#ifndef FRAME_H
#define FRAME_H

#include <rawcam.h>

/* Functions return 0, or -1 after printing the error */

/* Write a picture without the gaps between its lines: a raw frame or NV12 */
int frame_save(const char *path, const struct rawcam_picture *picture);

/*
 * Convert the file of the settings, a raw frame, to one with an NV12 picture.
 * The frame is processed several times, because the white balance of each pass
 * comes from the statistics of the pass before. The same frame always gives
 * the same picture, which makes this a test of the ISP.
 */
int frame_convert(const struct rawcam_settings *settings, const char *output,
                  int passes);

#endif
