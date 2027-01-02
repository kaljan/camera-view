/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    layout.c
 * @brief   Where the pictures of the cameras are on the screen
 */
#include "layout.h"

#include "message.h"

/* The screen of an old television in the middle */
static void narrow_area(struct rawcam_area *area)
{
    int width = area->height * 4 / 3 & ~1;

    if (width < area->width) {
        area->x = (area->width - width) / 2 & ~1;
        area->width = width;
    }
}

/* The window has the same distances to the sides of a narrower area */
static struct rawcam_area place_window(const struct rawcam_area *area,
                                       const struct rawcam_area *window,
                                       int screen_width)
{
    int room = screen_width - window->width;
    struct rawcam_area place = *window;

    if (place.width > area->width) {
        place.width = area->width;
    }
    place.x = room == 0 ? 0 : window->x * (area->width - place.width) / room;
    place.x = area->x + (place.x & ~1);
    return place;
}

int layout_make(struct layout *layout, const struct layout_settings *settings)
{
    const struct rawcam_area *window = &settings->window;
    int width;

    if (window->x + window->width > settings->width
        || window->y + window->height > settings->height) {
        message_error("The window is not inside the screen of %dx%d",
                      settings->width, settings->height);
        return -1;
    }
    *layout = (struct layout){
        .all = { 0, 0, settings->width, settings->height },
        .count = settings->count,
        .window = window->width > 0,
    };
    if (settings->narrow) {
        narrow_area(&layout->all);
    }
    width = layout->all.width / (layout->window ? 1 : layout->count) & ~1;
    for (int i = 0; i < layout->count; i++) {
        layout->views[i] = (struct rawcam_area){
            layout->all.x + i * width, 0, width, settings->height,
        };
    }
    if (layout->window) {
        layout->views[1] = place_window(&layout->all, window, settings->width);
    }
    return 0;
}

void layout_bars(const struct rawcam_area *all, const struct rawcam_area *used,
                 struct rawcam_area bars[LAYOUT_BARS])
{
    int right = used->x + used->width;
    int bottom = used->y + used->height;

    bars[0] = (struct rawcam_area){
        all->x, all->y, all->width, used->y - all->y,
    };
    bars[1] = (struct rawcam_area){
        all->x, bottom, all->width, all->y + all->height - bottom,
    };
    bars[2] = (struct rawcam_area){
        all->x, used->y, used->x - all->x, used->height,
    };
    bars[3] = (struct rawcam_area){
        right, used->y, all->x + all->width - right, used->height,
    };
}
