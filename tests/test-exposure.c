/* SPDX-License-Identifier: GPL-2.0-only */
#include "check.h"
#include "exposure.h"

#define MIN_LINES       1
#define MAX_LINES       1800
#define LINE_SECONDS    18.5e-6
#define FLICKER_LINES   541     /* 10 ms */
#define TARGET          0.45f

/* A camera in front of a scene; light 1: white with one line and gain 1 */
static float look(const struct exposure *exposure, double light)
{
    double value = light * exposure->lines
                   * sensor_gain_factor(exposure->sensor, exposure->gain);

    return (float)pow(value > 1.0 ? 1.0 : value, 1.0 / 2.2);
}

static int settle(struct exposure *exposure, double light)
{
    for (int i = 0; i < 50; i++) {
        if (!exposure_update(exposure, look(exposure, light))) {
            return i;
        }
    }
    return -1;
}

static void check_measure(void)
{
    static uint16_t raw[64 * 64];

    for (int i = 0; i < 64 * 64; i++) {
        raw[i] = 64;
    }
    CHECK_NEAR(exposure_measure(raw, 128, 64, 64), 0.0, 1e-6);
    for (int i = 0; i < 64 * 64; i++) {
        raw[i] = 1023;
    }
    CHECK_NEAR(exposure_measure(raw, 128, 64, 64), 1.0, 1e-6);
}

int main(void)
{
    const struct sensor *sensor = sensor_find("imx708");
    struct exposure exposure;

    check_measure();
    exposure_init(&exposure, sensor, TARGET, MIN_LINES, MAX_LINES,
                  LINE_SECONDS);

    /* A room: right brightness, whole periods of the lamps, little gain */
    CHECK(settle(&exposure, 2e-4) >= 0);
    CHECK_NEAR(look(&exposure, 2e-4), TARGET, 0.05);
    CHECK(exposure.lines % FLICKER_LINES == 0);

    /* The sun: shorter than a period, without gain */
    CHECK(settle(&exposure, 2e-2) >= 0);
    CHECK_NEAR(look(&exposure, 2e-2), TARGET, 0.05);
    CHECK(exposure.lines < FLICKER_LINES);
    CHECK(exposure.gain == sensor->min_gain);

    /* Night: everything at its limit, and it stays there */
    settle(&exposure, 1e-7);
    CHECK(exposure.gain == sensor->max_gain);
    CHECK(exposure.lines == MAX_LINES / FLICKER_LINES * FLICKER_LINES);
    CHECK(!exposure_update(&exposure, look(&exposure, 1e-7)));

    /* And back */
    CHECK(settle(&exposure, 2e-4) >= 0);
    CHECK_NEAR(look(&exposure, 2e-4), TARGET, 0.05);
    return CHECK_RESULT();
}
