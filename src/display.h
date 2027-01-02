/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    display.h
 * @brief   Pictures on the whole screen through DRM/KMS
 */
#ifndef DISPLAY_H
#define DISPLAY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <xf86drmMode.h>

#include "area.h"
#include "buffer.h"

#define DISPLAY_BUFFERS 2

struct display_buffer {
    uint32_t handle;
    uint32_t framebuffer;
    size_t stride;          /* bytes of a line */
    size_t size;
    void *pixels;
};

struct display {
    int fd;                 /* for poll(): the end of a page flip */
    uint32_t connector;
    uint32_t crtc;
    drmModeModeInfo mode;
    struct display_buffer background;   /* black */
    struct display_buffer video[DISPLAY_BUFFERS];
    struct display_buffer panel[DISPLAY_BUFFERS];
    uint32_t primary;       /* the first plane, it cannot scale */
    uint32_t plane;         /* of the picture */
    uint32_t panel_plane;   /* 0: no panel */
    uint32_t fb_property;   /* FB_ID, the same for all planes */
    int back;               /* buffer that is not shown */
    int panel_back;
    bool panel_drawn;       /* show it with the next picture */
    bool flip_pending;
};

/* Functions return 0, or -1 after printing the error */

/* Take the screen with the preferred mode of the display, black */
int display_open(struct display *display);

/*
 * Show DISPLAY_BUFFERS pictures of this size: the part 'source' of them in the
 * area 'target' of the screen, the rest stays black. The display controller
 * scales them. The one to fill next has the index 'back'; fill it only without
 * flip_pending.
 */
int display_open_video(struct display *display, enum picture_format format,
                       int width, int height, const struct buffer *pictures,
                       const struct area *source, const struct area *target);

/*
 * Put a panel above the picture, with ARGB8888 pixels that are not
 * premultiplied; it is transparent at first. After display_open_video().
 */
int display_open_panel(struct display *display,
                       const struct area *target);

/* Give the screen back: the kernel shows the console again */
void display_close(struct display *display);

/* The buffer to draw the panel in; only without flip_pending */
struct display_buffer *display_panel(struct display *display);

/* Show the back buffer at the next refresh, and the panel if it was drawn */
int display_flip(struct display *display);

/* Call when the descriptor is readable */
int display_handle_events(struct display *display);

#endif
