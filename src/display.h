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

#include <rawcam.h>

#define DISPLAY_PICTURES    RAWCAM_PICTURES_MAX
#define DISPLAY_PANELS      2

struct display_buffer {
    uint32_t handle;
    uint32_t framebuffer;
    size_t stride;          /* bytes of a line */
    size_t size;
    void *pixels;
    unsigned int memory;    /* of the picture that it shows, or 0 */
};

struct display {
    int fd;                 /* for poll(): the end of a page flip */
    uint32_t connector;
    uint32_t crtc;
    drmModeModeInfo mode;
    struct display_buffer background;   /* black */
    struct display_buffer video[DISPLAY_PICTURES];
    struct display_buffer panel[DISPLAY_PANELS];
    uint32_t primary;       /* the first plane, it cannot scale */
    uint32_t plane;         /* of the picture */
    uint32_t panel_plane;   /* 0: no panel */
    uint32_t fb_property;   /* FB_ID, the same for all planes */
    int pictures;           /* those with a higher index are to be forgotten */
    const struct rawcam_picture *shown;     /* NULL: none yet */
    const struct rawcam_picture *next;      /* from the next refresh on */
    int panel_back;
    bool panel_drawn;       /* show it with the next picture */
    bool flip_pending;
};

/* Functions return 0, or -1 after printing the error */

/* Take the screen with the preferred mode of the display, black */
int display_open(struct display *display);

/*
 * For these pictures, one kind in one size: the part 'source' of them in the
 * area 'target' of the screen, the rest stays black. The display controller
 * scales them.
 */
int display_open_video(struct display *display,
                       const struct rawcam_picture *const *pictures, int count,
                       const struct rawcam_area *source,
                       const struct rawcam_area *target);

/*
 * After their number has changed: the display gives the memory of the others
 * back, as soon as they are not shown. It finds new pictures by itself.
 */
void display_set_pictures(struct display *display, int count);

/*
 * Put a panel above the picture, with ARGB8888 pixels that are not
 * premultiplied; it is transparent at first. After display_open_video().
 */
int display_open_panel(struct display *display,
                       const struct rawcam_area *target);

/* Give the screen back: the kernel shows the console again */
void display_close(struct display *display);

/* The buffer to draw the panel in; only without flip_pending */
struct display_buffer *display_panel(struct display *display);

/*
 * Show one of the pictures at the next refresh, and the panel if it was drawn;
 * only without flip_pending. The display is a user of the picture until
 * another one is shown.
 */
int display_flip(struct display *display,
                 const struct rawcam_picture *picture);

/* Call when the descriptor is readable */
int display_handle_events(struct display *display);

#endif
