/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    display.h
 * @brief   Pictures on the whole screen through DRM/KMS: XRGB8888, or NV12
 *          that the display controller scales and converts
 */
#ifndef DISPLAY_H
#define DISPLAY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <xf86drmMode.h>

#define DISPLAY_BUFFERS 2

struct display_area {
    int x;
    int y;
    int width;
    int height;
};

struct display_buffer {
    uint32_t handle;
    uint32_t framebuffer;
    size_t stride;          /* bytes of a line */
    size_t size;
    void *pixels;
};

/* An NV12 picture in a DMA-BUF */
struct display_picture {
    int fd;
    size_t stride;
    size_t uv_offset;
};

struct display {
    int fd;                 /* for poll(): the end of a page flip */
    uint32_t connector;
    uint32_t crtc;
    drmModeModeInfo mode;
    struct display_buffer buffers[DISPLAY_BUFFERS];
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
 * Show DISPLAY_BUFFERS NV12 pictures of this size (BT.601, full range)
 * instead: the part 'source' of them in the area 'target' of the screen, the
 * rest stays black. The one to fill next has the index 'back'.
 */
int display_open_video(struct display *display, int width, int height,
                       const struct display_picture *pictures,
                       const struct display_area *source,
                       const struct display_area *target);

/*
 * Put a panel above the picture, with ARGB8888 pixels that are not
 * premultiplied; it is transparent at first. After display_open_video().
 */
int display_open_panel(struct display *display,
                       const struct display_area *target);

/* Give the screen back: the kernel shows the console again */
void display_close(struct display *display);

/* The buffer to draw in; only without flip_pending, and not for video */
struct display_buffer *display_back(struct display *display);

/* The buffer to draw the panel in; only without flip_pending */
struct display_buffer *display_panel(struct display *display);

/* Show the back buffer at the next refresh, and the panel if it was drawn */
int display_flip(struct display *display);

/* Call when the descriptor is readable */
int display_handle_events(struct display *display);

#endif
