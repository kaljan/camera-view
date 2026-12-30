/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    camera.h
 * @brief   Raw frames of a camera through the CSI receiver of the AM67A
 */
#ifndef CAMERA_H
#define CAMERA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "media.h"
#include "sensor.h"

#define CAMERA_BUFFERS      4
#define CAMERA_RATE         30  /* frames per second */
#define CAMERA_BLACK_LEVEL  64  /* what the sensors give without light */

struct camera {
    const struct sensor *sensor;
    const char *variant;    /* of the module, see sensor_variant() */
    const char *name;       /* of the sensor device, begins with the driver */
    int connector;
    int fd;                 /* capture node, for poll() */
    int sensor_fd;
    int lens_fd;            /* -1: the lens does not move */
    int width;
    int height;
    size_t stride;          /* bytes of a line */
    bool turned;            /* by 180 degrees: BGGR instead of RGGB */
    struct {
        void *data;
        size_t size;
        int descriptor;     /* only if imported */
    } buffers[CAMERA_BUFFERS];
    unsigned int buffer_count;
    bool imported;          /* the buffers belong to somebody else */
};

/* Functions return 0, or -1 after printing the error */
int camera_open(struct camera *camera, const struct media_camera *devices,
                const struct sensor *sensor, int connector, bool turned);

/* Then the memory for the frames: its own, or CAMERA_BUFFERS DMA-BUFs */
int camera_allocate(struct camera *camera);
int camera_import(struct camera *camera, const int *descriptors,
                  void *const *data, size_t size);

void camera_close(struct camera *camera);

/* Limits of the exposure in lines and the time of a line in seconds */
int camera_get_timing(struct camera *camera, int *min_lines, int *max_lines,
                      double *line_seconds);

int camera_set_exposure(struct camera *camera, int lines);
int camera_set_gain(struct camera *camera, int gain);

/* 0-1023, larger is nearer; only for a lens that moves */
int camera_set_focus(struct camera *camera, int position);

int camera_start(struct camera *camera);

/* 1: a frame, to be given back with camera_release(); 0: none ready */
int camera_acquire(struct camera *camera, unsigned int *index,
                   const uint16_t **frame);
int camera_release(struct camera *camera, unsigned int index);

#endif
