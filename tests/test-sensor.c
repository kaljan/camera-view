/* SPDX-License-Identifier: GPL-2.0-only */
#include <stddef.h>
#include <string.h>

#include "check.h"
#include "sensor.h"

int main(void)
{
    static const char *const names[] = { "imx219", "imx477", "imx708" };

    CHECK(sensor_find("imx708_wide_noir 4-001a")->dcc_id == 708);
    CHECK(sensor_find("ov5640 4-003c") == NULL);
    CHECK(sensor_find("") == NULL);
    CHECK(strcmp(sensor_variant("imx708_wide_noir 4-001a"), " Wide NoIR") == 0);
    CHECK(strcmp(sensor_variant("imx708_noir 4-001a"), " NoIR") == 0);
    CHECK(strcmp(sensor_variant("imx219 4-0010"), "") == 0);

    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        const struct sensor *sensor = sensor_find(names[i]);

        /* A code and its factor belong together; limits are kept */
        for (int code = sensor->min_gain; code <= sensor->max_gain; code++) {
            CHECK_NEAR(sensor_gain_code(sensor,
                                        sensor_gain_factor(sensor, code)),
                       code, 0);
        }
        CHECK(sensor_gain_code(sensor, 1000.0f) == sensor->max_gain);
        CHECK(sensor_gain_code(sensor, 0.5f) == sensor->min_gain);
        /* The ISP takes lines of n * 16 bytes */
        CHECK(sensor->width * 2 % 16 == 0);
        CHECK(sensor->height % 2 == 0);
    }
    return CHECK_RESULT();
}
