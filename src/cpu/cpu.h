/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    cpu.h
 * @brief   Conversion on the processor, for any board
 *
 * The pictures are XRGB8888 with half the width and height of the frames.
 */
#ifndef CPU_H
#define CPU_H

#include "converter.h"

extern const struct converter_ops cpu_converter;
extern const struct mosaic_ops cpu_mosaic;

#endif
