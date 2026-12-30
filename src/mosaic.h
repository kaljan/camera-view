/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    mosaic.h
 * @brief   The pictures of several cameras in one, for a display that cannot
 *          scale more than one of them
 */
#ifndef MOSAIC_H
#define MOSAIC_H

#include <stdbool.h>

#include "display.h"
#include "isp.h"

#define MOSAIC_TILES    2

struct mosaic;

/* A black NV12 picture of this size; NULL after printing the error */
struct mosaic *mosaic_open(int width, int height);

/* Before the ISPs that it uses, after the users of its pictures */
void mosaic_close(struct mosaic *mosaic);

/* Functions return 0, or -1 after printing the error */

/*
 * Put a part of the picture of an ISP into an area. All numbers are even, and
 * the area is not larger than the part. The second tile may be above the first.
 */
int mosaic_add(struct mosaic *mosaic, const struct isp *isp,
               const struct display_area *source,
               const struct display_area *target, bool above);

/* After the last tile */
int mosaic_start(struct mosaic *mosaic);

/* Fill the picture with the last frame of each ISP */
int mosaic_compose(struct mosaic *mosaic, unsigned int index);

/* There are ISP_PICTURES of them */
const struct isp_buffer *mosaic_picture(const struct mosaic *mosaic,
                                        unsigned int index);

#endif
