/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    sensor.c
 * @brief   What differs between the camera sensors
 */
#include "sensor.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>

static const struct sensor sensors[] = {
    {
        /*
         * The 1920x1080 mode of the driver bins only the lines, which makes
         * the picture half as high as it should be.
         */
        .driver = "imx219",
        .label = "IMX219",
        .product = "Camera Module 2",
        .width = 1640,
        .height = 1232,
        .gain_base = 256,
        .min_gain = 0,
        .max_gain = 232,
        .dcc_id = 219,
    },
    {
        .driver = "imx708",
        .label = "IMX708",
        .product = "Camera Module 3",
        .width = 2304,
        .height = 1296,
        .gain_base = 1024,
        .min_gain = 112,
        .max_gain = 960,
        .dcc_id = 708,
        /*
         * Raspberry Pi: infinity is at 445, or 420 with the wide lens, and
         * 10 cm at 765, or 563
         */
        .focus_far = 384,
        .focus_near = 832,
    },
    {
        .driver = "imx477",
        .label = "IMX477",
        .product = "High Quality Camera",
        /* The driver of Raspberry Pi has 2028; the ISP needs lines of n * 16 bytes */
        .width = 2024,
        .height = 1520,
        .gain_base = 1024,
        .min_gain = 0,
        .max_gain = 978,
        .dcc_id = 477,
    },
};

const struct sensor *sensor_find(const char *device)
{
    for (size_t i = 0; i < sizeof(sensors) / sizeof(sensors[0]); i++) {
        if (strncmp(device, sensors[i].driver,
                    strlen(sensors[i].driver)) == 0) {
            return &sensors[i];
        }
    }
    return NULL;
}

const struct sensor *sensor_of_file(const char *path)
{
    struct stat file;

    if (stat(path, &file) < 0) {
        return NULL;
    }
    for (size_t i = 0; i < sizeof(sensors) / sizeof(sensors[0]); i++) {
        if (file.st_size == (off_t)sensors[i].width * sensors[i].height
                                * (off_t)sizeof(uint16_t)) {
            return &sensors[i];
        }
    }
    return NULL;
}

/* Only the driver of the IMX708 has the variant in the name */
const char *sensor_variant(const char *device)
{
    int wide = strstr(device, "_wide") != NULL;

    if (strstr(device, "_noir") != NULL) {
        return wide ? " Wide NoIR" : " NoIR";
    }
    return wide ? " Wide" : "";
}

float sensor_gain_factor(const struct sensor *sensor, int code)
{
    return (float)sensor->gain_base / (float)(sensor->gain_base - code);
}

int sensor_gain_code(const struct sensor *sensor, float factor)
{
    float base = (float)sensor->gain_base;
    int code = (int)(base - base / factor + 0.5f);

    if (code < sensor->min_gain) {
        return sensor->min_gain;
    }
    return code > sensor->max_gain ? sensor->max_gain : code;
}
