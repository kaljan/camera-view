/* SPDX-License-Identifier: GPL-2.0-only */
#include "area.h"
#include "check.h"

static void check_area(const struct rawcam_area *area, int x, int y, int width,
                       int height)
{
    CHECK_NEAR(area->x, x, 0);
    CHECK_NEAR(area->y, y, 0);
    CHECK_NEAR(area->width, width, 0);
    CHECK_NEAR(area->height, height, 0);
}

int main(void)
{
    const struct rawcam_area screen = { 0, 0, 1024, 600 };
    const struct rawcam_area half = { 512, 0, 512, 600 };
    struct rawcam_area source;
    struct rawcam_area target;

    /* Fill: the sides are cut off */
    area_place(2304, 1296, true, false, &screen, &source, &target);
    check_area(&source, 46, 0, 2212, 1296);
    check_area(&target, 0, 0, 1024, 600);

    /* Fit: bars above and below */
    area_place(2304, 1296, true, true, &screen, &source, &target);
    check_area(&source, 0, 0, 2304, 1296);
    check_area(&target, 0, 12, 1024, 576);

    /* The place of the screen counts */
    area_place(2304, 1296, true, true, &half, &source, &target);
    check_area(&target, 512, 156, 512, 288);

    /* Not scalable: the middle in its own size */
    area_place(1152, 648, false, false, &screen, &source, &target);
    check_area(&source, 64, 24, 1024, 600);
    check_area(&target, 0, 0, 1024, 600);

    /* Never enlarged */
    area_place(640, 480, true, false, &screen, &source, &target);
    check_area(&source, 0, 0, 640, 480);
    check_area(&target, 192, 60, 640, 480);

    /* Whatever the sizes: even, and inside */
    for (int width = 160; width <= 2304; width += 334) {
        for (int height = 120; height <= 1520; height += 202) {
            for (int fit = 0; fit < 2; fit++) {
                area_place(width, height, true, fit, &half, &source, &target);
                CHECK(((source.x | source.y | source.width | source.height)
                       & 1) == 0);
                CHECK(((target.x | target.y | target.width | target.height)
                       & 1) == 0);
                CHECK(source.x >= 0 && source.x + source.width <= width);
                CHECK(source.y >= 0 && source.y + source.height <= height);
                CHECK(target.x >= 512 && target.x + target.width <= 1024);
                CHECK(target.y >= 0 && target.y + target.height <= 600);
                CHECK(target.width <= source.width);
            }
        }
    }

    /* What two areas have in common */
    source = (struct rawcam_area){ 480, 500, 100, 300 };
    target = area_common(&half, &source);
    check_area(&target, 512, 500, 68, 100);
    target = area_common(&source, &half);
    check_area(&target, 512, 500, 68, 100);
    source.x = 400;
    target = area_common(&half, &source);
    CHECK(target.width == 0 && target.height == 100);
    return CHECK_RESULT();
}
