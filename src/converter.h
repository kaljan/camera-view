/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    converter.h
 * @brief   Raw Bayer frames to pictures, by different hardware
 *
 * Each implementation is in its own directory and is chosen at build time. It
 * allocates the memory for the pictures and tells their format and size. It
 * also allocates the memory for the raw frames if its hardware reads them;
 * otherwise it leaves that to the camera.
 */
#ifndef CONVERTER_H
#define CONVERTER_H

#include <stdbool.h>

#include "area.h"
#include "buffer.h"
#include "sensor.h"

#define CONVERTER_RAW_BUFFERS   4
#define CONVERTER_PICTURES      2
#define MOSAIC_TILES            2

/* The frames: 10 bits in 16-bit words, RGGB or BGGR */
struct converter_settings {
    const struct sensor *sensor;
    const char *name;               /* of the sensor device, with its module */
    int width;
    int height;
    bool blue_first;                /* BGGR */
    const char *directory;          /* settings of the hardware; NULL: usual */
};

/* How a frame was taken; an ISP selects its settings by these values */
struct frame_exposure {
    unsigned int time_us;
    unsigned int gain;              /* 1024 is 1.0 */
};

/* About the last frame; zeros for what the implementation does not know */
struct converter_result {
    unsigned int wb_gains[4];       /* of the pixels of a cell; 512 is 1.0 */
    unsigned int color_temperature;
    unsigned int process_us;        /* time in the hardware */
    unsigned int balance_us;        /* time of the white balance on the CPU */
};

/* An implementation puts it at the beginning of its own structure */
struct converter {
    const struct converter_ops *ops;
    enum picture_format format;
    int width;                      /* of the pictures */
    int height;
    struct buffer raw[CONVERTER_RAW_BUFFERS];   /* without data: see above */
    struct buffer pictures[CONVERTER_PICTURES];
    unsigned int last;              /* the picture of the last frame */
};

/* The pictures of several converters in one; the same rule */
struct mosaic {
    const struct mosaic_ops *ops;
    enum picture_format format;
    struct buffer pictures[CONVERTER_PICTURES];
};

/*
 * What an implementation can do. Functions return 0 or an object, or -1 or NULL
 * after printing the error. Close must accept an object that is half open.
 */
struct mosaic_ops {
    /* Black pictures of this size */
    struct mosaic *(*open)(int width, int height);
    void (*close)(struct mosaic *mosaic);
    int (*add)(struct mosaic *mosaic, const struct converter *converter,
               const struct area *source, const struct area *target,
               bool above);
    int (*start)(struct mosaic *mosaic);    /* NULL: nothing to do */
    int (*compose)(struct mosaic *mosaic, unsigned int picture);
};

struct converter_ops {
    const char *name;
    bool scalable;                  /* others may scale its pictures */
    struct converter *(*open)(const struct converter_settings *settings);
    void (*close)(struct converter *converter);
    int (*process)(struct converter *converter, unsigned int raw,
                   unsigned int picture, const struct frame_exposure *exposure,
                   struct converter_result *result);
    /* Only this part of the pictures is needed. NULL: it makes all of them */
    void (*limit)(struct converter *converter, const struct area *part);
    const struct mosaic_ops *mosaic;    /* NULL: cannot */
};

/* "vpac" or "cpu"; NULL after printing that the program was built without it */
const struct converter_ops *converter_find(const char *name);

/* NULL after printing the error */
struct converter *converter_open(const struct converter_ops *ops,
                                 const struct converter_settings *settings);

/* Close the other users of its buffers before it; NULL is allowed */
void converter_close(struct converter *converter);

/*
 * Convert a raw buffer into a picture. The white balance may come from the
 * frames before, so the first ones may have wrong colours.
 */
int converter_process(struct converter *converter, unsigned int raw,
                      unsigned int picture,
                      const struct frame_exposure *exposure,
                      struct converter_result *result);

void converter_limit(struct converter *converter, const struct area *part);

/* For pictures of converters with these operations; NULL after an error */
struct mosaic *mosaic_open(const struct converter_ops *ops, int width,
                           int height);

/* Before the converters that it uses, after the users of its pictures */
void mosaic_close(struct mosaic *mosaic);

/*
 * Put a part of the pictures of a converter into an area. All numbers are even,
 * and the area is not larger than the part. The second tile may be above the
 * first one.
 */
int mosaic_add(struct mosaic *mosaic, const struct converter *converter,
               const struct area *source, const struct area *target,
               bool above);

/* After the last tile */
int mosaic_start(struct mosaic *mosaic);

/* Fill a picture with the last one of each converter */
int mosaic_compose(struct mosaic *mosaic, unsigned int picture);

#endif
