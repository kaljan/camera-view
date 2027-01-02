/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    area.c
 * @brief   Parts of pictures and of the screen
 */
#include "area.h"

/* One direction of the picture: a part of it, a part of the screen */
struct span {
    int source;
    int source_size;
    int target;
    int target_size;
};

static int smaller(int a, int b)
{
    return a < b ? a : b;
}

static int larger(int a, int b)
{
    return a > b ? a : b;
}

static struct span place_span(int picture, int screen, double scale)
{
    int target = smaller((int)(picture * scale + 0.5), screen) & ~1;
    int source = smaller((int)(target / scale + 0.5), picture) & ~1;

    return (struct span){
        .source = (picture - source) / 2 & ~1,
        .source_size = source,
        .target = (screen - target) / 2 & ~1,
        .target_size = target,
    };
}

void area_place(int width, int height, bool scalable, bool fit,
                const struct rawcam_area *screen, struct rawcam_area *source,
                struct rawcam_area *target)
{
    double across = (double)screen->width / width;
    double down = (double)screen->height / height;
    double scale = (across < down) == fit ? across : down;
    struct span x;
    struct span y;

    if (!scalable || scale > 1.0) {
        scale = 1.0;
    }
    x = place_span(width, screen->width, scale);
    y = place_span(height, screen->height, scale);
    *source = (struct rawcam_area){
        x.source, y.source, x.source_size, y.source_size,
    };
    *target = (struct rawcam_area){
        screen->x + x.target, screen->y + y.target,
        x.target_size, y.target_size,
    };
}

struct rawcam_area area_common(const struct rawcam_area *a,
                               const struct rawcam_area *b)
{
    int left = larger(a->x, b->x);
    int top = larger(a->y, b->y);
    int right = smaller(a->x + a->width, b->x + b->width);
    int bottom = smaller(a->y + a->height, b->y + b->height);

    return (struct rawcam_area){
        left, top, larger(right - left, 0), larger(bottom - top, 0),
    };
}
