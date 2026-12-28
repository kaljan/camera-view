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
    const char *settings;   /* directory with those of the ISP, or NULL */
    unsigned int dcc_id;    /* of these settings */
};

/* The sensor of a V4L2 device, NULL if it is not known */
const struct sensor *sensor_find(const char *device);

/* What the driver knows about the module: " Wide", " NoIR", both, or nothing */
const char *sensor_variant(const char *device);

float sensor_gain_factor(const struct sensor *sensor, int code);

/* The nearest code that the sensor has */
int sensor_gain_code(const struct sensor *sensor, float factor);

#endif
