/* SPDX-License-Identifier: GPL-2.0-only */
#include <string.h>

#include "check.h"
#include "layout.h"

static void check_area(const struct rawcam_area *area, int x, int y, int width,
                       int height)
{
    CHECK_NEAR(area->x, x, 0);
    CHECK_NEAR(area->y, y, 0);
    CHECK_NEAR(area->width, width, 0);
    CHECK_NEAR(area->height, height, 0);
}

/* The bars and the used part together cover everything once */
static void check_bars(const struct rawcam_area *all,
                       const struct rawcam_area *used)
{
    static unsigned char pixels[600][1024];
    struct rawcam_area parts[LAYOUT_BARS + 1];

    memset(pixels, 0, sizeof(pixels));
    layout_bars(all, used, parts);
    parts[LAYOUT_BARS] = *used;
    for (int i = 0; i <= LAYOUT_BARS; i++) {
        for (int y = 0; y < parts[i].height; y++) {
            for (int x = 0; x < parts[i].width; x++) {
                pixels[parts[i].y + y][parts[i].x + x]++;
            }
        }
    }
    for (int y = 0; y < 600; y++) {
        for (int x = 0; x < 1024; x++) {
            int inside = x >= all->x && x < all->x + all->width
                         && y >= all->y && y < all->y + all->height;

            if (pixels[y][x] != inside) {
                CHECK(pixels[y][x] == inside);
                return;
            }
        }
    }
}

int main(void)
{
    struct layout_settings settings = { .width = 1024, .height = 600 };
    const struct rawcam_area half = { 512, 0, 512, 600 };
    const struct rawcam_area fitted = { 512, 156, 512, 288 };
    const struct rawcam_area small = { 600, 100, 200, 300 };
    struct layout layout;

    settings.count = 1;
    CHECK(layout_make(&layout, &settings) == 0 && !layout.window);
    check_area(&layout.views[0], 0, 0, 1024, 600);

    settings.count = 2;
    CHECK(layout_make(&layout, &settings) == 0);
    check_area(&layout.views[0], 0, 0, 512, 600);
    check_area(&layout.views[1], 512, 0, 512, 600);

    settings.narrow = true;
    CHECK(layout_make(&layout, &settings) == 0);
    check_area(&layout.all, 112, 0, 800, 600);
    check_area(&layout.views[0], 112, 0, 400, 600);
    check_area(&layout.views[1], 512, 0, 400, 600);

    /* A window in the corner stays there in the narrow area */
    settings.window = (struct rawcam_area){ 704, 0, 320, 180 };
    CHECK(layout_make(&layout, &settings) == 0 && layout.window);
    check_area(&layout.views[0], 112, 0, 800, 600);
    check_area(&layout.views[1], 592, 0, 320, 180);
    settings.window = (struct rawcam_area){ 0, 0, 1024, 600 };
    CHECK(layout_make(&layout, &settings) == 0);
    check_area(&layout.views[1], 112, 0, 800, 600);

    settings.narrow = false;
    settings.window = (struct rawcam_area){ 680, 20, 320, 180 };
    CHECK(layout_make(&layout, &settings) == 0);
    check_area(&layout.views[0], 0, 0, 1024, 600);
    check_area(&layout.views[1], 680, 20, 320, 180);
    settings.window.x = 706;
    CHECK(layout_make(&layout, &settings) < 0);

    check_bars(&half, &half);
    check_bars(&half, &fitted);
    check_bars(&half, &small);
    return CHECK_RESULT();
}
