/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    vpac.h
 * @brief   Conversion to NV12 with the hardware ISP of the AM67A
 *
 * The pictures have the size of the frames. For several cameras the hardware
 * scaler puts them together.
 */
#ifndef VPAC_H
#define VPAC_H

#include "converter.h"

/* With a directory for each camera, named as its driver names the sensor */
#define VPAC_SETTINGS   "/usr/share/ti-vision-apps/dcc"

extern const struct converter_ops vpac_converter;
extern const struct mosaic_ops vpac_mosaic;

#endif
