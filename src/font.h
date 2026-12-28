/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    font.h
 * @brief   Font of the text on the picture
 */
#ifndef FONT_H
#define FONT_H

#include <stdint.h>

#define FONT_WIDTH      12
#define FONT_HEIGHT     24
#define FONT_FIRST      ' '
#define FONT_GLYPHS     96
#define FONT_DEGREE     "\x7f"  /* the degree sign follows the ASCII ones */

/* Lines from the top; bit FONT_WIDTH - 1 is the left pixel */
extern const uint16_t font_glyphs[FONT_GLYPHS][FONT_HEIGHT];

#endif
