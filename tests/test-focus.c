/* SPDX-License-Identifier: GPL-2.0-only */
#include <stdbool.h>

#include "check.h"
#include "focus.h"

#define START       480
#define FRAMES_MAX  300

/* The contrast of a scene that is sharp with the lens at 'sharp' */
static float look(int position, double sharp, double contrast)
{
    double distance = (position - sharp) / 90.0;

    return (float)(contrast * (0.1 + exp(-distance * distance)));
}

/* Frames until the lens rests, -1: never */
static int settle(struct focus *focus, double sharp, double contrast)
{
    for (int i = 0; i < FRAMES_MAX; i++) {
        if (focus_due(focus)) {
            focus_update(focus, look(focus->position, sharp, contrast), true);
        }
        if (focus->state == FOCUS_WATCH) {
            return i;
        }
    }
    return -1;
}

/* true: a new search begins within so many frames */
static bool starts_again(struct focus *focus, double sharp, double contrast)
{
    for (int i = 0; i < FRAMES_MAX; i++) {
        if (focus_due(focus)) {
            focus_update(focus, look(focus->position, sharp, contrast), true);
        }
        if (focus_searching(focus)) {
            return true;
        }
    }
    return false;
}

static void check_measure(void)
{
    static uint16_t raw[192 * 192];

    for (int i = 0; i < 192 * 192; i++) {
        raw[i] = 500;
    }
    CHECK_NEAR(focus_measure(raw, 384, 192, 192), 0.0, 1e-6);
    for (int i = 0; i < 192 * 192; i++) {
        raw[i] = i / 8 % 2 == 0 ? 300 : 700;
    }
    CHECK(focus_measure(raw, 384, 192, 192) > 0.01f);
}

int main(void)
{
    const struct sensor *sensor = sensor_find("imx708");
    struct focus focus;

    check_measure();

    /* Everywhere between the limits */
    for (int sharp = sensor->focus_far; sharp <= sensor->focus_near;
         sharp += 28) {
        focus_init(&focus, sensor, START);
        CHECK(settle(&focus, sharp, 0.02) >= 0);
        CHECK_NEAR(focus.position, sharp, 20);
    }

    /* It waits for the light */
    focus_init(&focus, sensor, START);
    for (int i = 0; i < 100; i++) {
        if (focus_due(&focus)) {
            CHECK(!focus_update(&focus, 0.01f, false));
        }
    }
    CHECK(focus.state == FOCUS_WAIT && focus.position == START);

    /* It rests in front of the same scene, and follows another one */
    CHECK(settle(&focus, 600, 0.02) >= 0);
    CHECK(!starts_again(&focus, 600, 0.02));
    CHECK(starts_again(&focus, 700, 0.005));
    CHECK(settle(&focus, 700, 0.005) >= 0);
    CHECK_NEAR(focus.position, 700, 20);

    /* A wall without contrast: back to the place before */
    focus_init(&focus, sensor, START);
    for (int i = 0; i < FRAMES_MAX && focus.state != FOCUS_WATCH; i++) {
        if (focus_due(&focus)) {
            focus_update(&focus, 0.001f, true);
        }
    }
    CHECK(focus.state == FOCUS_WATCH && focus.position == START);

    /* A lens that was set by hand */
    focus = (struct focus){ .position = START };
    CHECK(!focus_due(&focus) && !focus_searching(&focus));
    return CHECK_RESULT();
}
