/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    panel.c
 * @brief   Lines of text on a translucent panel
 *
 * It is drawn in normal memory: reading the memory of the display is slow. The
 * letters have a dark edge, because the picture behind them may be bright.
 */
#include "panel.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define BACKGROUND      0x401e1e1eu     /* 25 % opaque */
#define EDGE            0xff1e1e1eu

static const uint32_t colours[] = {
    [PANEL_NAME] = 0xffff6a1au,     /* like a neon tube */
    [PANEL_VALUE] = 0xff4ff0d0u,    /* like a vacuum fluorescent display */
};

static void clear_lines(struct panel *panel, int top, int count)
{
    for (int y = top; y < top + count; y++) {
        for (int x = 0; x < PANEL_WIDTH; x++) {
            panel->pixels[y][x] = BACKGROUND;
        }
    }
}

void panel_clear(struct panel *panel)
{
    clear_lines(panel, 0, PANEL_HEIGHT);
}

void panel_clear_row(struct panel *panel, int row)
{
    clear_lines(panel, PANEL_BORDER + row * FONT_HEIGHT, FONT_HEIGHT);
}

/* The border of the panel is wider than the edge, so all stays inside */
static void draw_edge(struct panel *panel, int x, int y, uint32_t colour)
{
    for (int j = y - 1; j <= y + 1; j++) {
        for (int i = x - 1; i <= x + 1; i++) {
            if (panel->pixels[j][i] != colour) {
                panel->pixels[j][i] = EDGE;
            }
        }
    }
}

static void draw_glyph(struct panel *panel, int left, int top, char character,
                       uint32_t colour)
{
    int index = (unsigned char)character - FONT_FIRST;

    if (index < 0 || index >= FONT_GLYPHS) {
        index = '?' - FONT_FIRST;
    }
    for (int y = 0; y < FONT_HEIGHT; y++) {
        for (int x = 0; x < FONT_WIDTH; x++) {
            if (font_glyphs[index][y] >> (FONT_WIDTH - 1 - x) & 1) {
                draw_edge(panel, left + x, top + y, colour);
                panel->pixels[top + y][left + x] = colour;
            }
        }
    }
}

int panel_print(struct panel *panel, int row, int column,
                enum panel_colour colour, const char *format, ...)
{
    char text[PANEL_COLUMNS + 1];
    va_list arguments;

    va_start(arguments, format);
    vsnprintf(text, sizeof(text), format, arguments);
    va_end(arguments);
    for (const char *c = text; *c != '\0' && column < PANEL_COLUMNS; c++) {
        draw_glyph(panel, PANEL_BORDER + column * FONT_WIDTH,
                   PANEL_BORDER + row * FONT_HEIGHT, *c, colours[colour]);
        column++;
    }
    return column;
}

void panel_copy(const struct panel *panel, void *pixels, size_t stride)
{
    for (int y = 0; y < PANEL_HEIGHT; y++) {
        memcpy((uint8_t *)pixels + (size_t)y * stride, panel->pixels[y],
               sizeof(panel->pixels[y]));
    }
}
