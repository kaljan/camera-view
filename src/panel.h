/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    panel.h
 * @brief   Lines of text on a translucent panel
 */
#ifndef PANEL_H
#define PANEL_H

#include <stddef.h>
#include <stdint.h>

#include "font.h"

#define PANEL_COLUMNS   26
#define PANEL_ROWS      8
#define PANEL_BORDER    10
#define PANEL_WIDTH     (PANEL_COLUMNS * FONT_WIDTH + 2 * PANEL_BORDER)
#define PANEL_HEIGHT    (PANEL_ROWS * FONT_HEIGHT + 2 * PANEL_BORDER)

/* ARGB8888, not premultiplied */
struct panel {
    uint32_t pixels[PANEL_HEIGHT][PANEL_WIDTH];
};

enum panel_colour { PANEL_NAME, PANEL_VALUE };

void panel_clear(struct panel *panel);
void panel_clear_row(struct panel *panel, int row);

/* Returns the column after the text; what does not fit is left out */
int panel_print(struct panel *panel, int row, int column,
                enum panel_colour colour, const char *format, ...)
    __attribute__((format(printf, 5, 6)));

/* The stride is in bytes */
void panel_copy(const struct panel *panel, void *pixels, size_t stride);

#endif
