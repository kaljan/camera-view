/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    sensor.h
 * @brief   What differs between the camera sensors
 *
 * Common to all of them: 10 bits, RGGB, and 64 for a pixel without light.
 */
#ifndef SENSOR_H
#define SENSOR_H

struct sensor {
    const char *driver;     /* the name of the device begins with it */
    const char *label;
    const char *product;    /* the camera with this sensor */
    int width;              /* mode with the whole area, 2x2 pixels in one */
    int height;
    int gain_base;          /* code c amplifies base / (base - c) times */
    int min_gain;           /* codes */
    int max_gain;
    unsigned int dcc_id;    /* of the settings of the ISP */
    int focus_far;          /* where the lens can be sharp, if it moves */
    int focus_near;
};

/* The sensor of a V4L2 device, NULL if it is not known */
const struct sensor *sensor_find(const char *device);

/* The sensor whose raw frames have this size in a file, or NULL */
const struct sensor *sensor_of_file(const char *path);

/* What the driver knows about the module: " Wide", " NoIR", both, or nothing */
const char *sensor_variant(const char *device);

float sensor_gain_factor(const struct sensor *sensor, int code);

/* The nearest code that the sensor has */
int sensor_gain_code(const struct sensor *sensor, float factor);

#endif
