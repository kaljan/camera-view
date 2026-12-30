/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    isp.h
 * @brief   Raw Bayer frames to NV12 with the hardware ISP of the AM67A
 */
#ifndef ISP_H
#define ISP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * What the ISP must know about the sensor. The settings are made for RGGB; if
 * the frames begin with blue (BGGR), the module exchanges red and blue in them.
 */
struct isp_sensor {
    unsigned int dcc_id;            /* camera_module_id of the DCC files */
    unsigned int bits;              /* of a pixel, in 16-bit words */
    const char *viss_file;          /* settings of the ISP */
    const char *aewb_file;          /* settings of the white balance */
    bool blue_first;
};

/* How a frame was taken; the ISP selects its settings by these values */
struct isp_exposure {
    unsigned int time_us;
    unsigned int gain;              /* 1024 is 1.0 */
};

/* What the statistics of the last frame gave */
struct isp_result {
    unsigned int wb_gains[4];       /* of the pixels of a cell; 512 is 1.0 */
    unsigned int color_temperature;
    unsigned int process_us;        /* time in the ISP */
    unsigned int aewb_us;           /* time of the white balance on the CPU */
};

#define ISP_RAW_BUFFERS     4
#define ISP_PICTURES        2

/*
 * Memory of the ISP. Other devices use it through the descriptor (DMA-BUF).
 * The CPU may touch the data only between isp_begin_cpu() and isp_end_cpu().
 */
struct isp_buffer {
    void *data;
    size_t size;
    int fd;
    size_t stride;                  /* bytes of a line */
    size_t uv_offset;               /* of a picture: here UV follows Y */
};

struct isp;

/* NULL after printing the error */
struct isp *isp_open(const struct isp_sensor *sensor, int width, int height);
void isp_close(struct isp *isp);

/* The buffers live until isp_close(): close their other users before it */
const struct isp_buffer *isp_raw_buffer(const struct isp *isp,
                                        unsigned int index);
const struct isp_buffer *isp_picture(const struct isp *isp,
                                     unsigned int index);

/* Functions return 0, or -1 after printing the error */
int isp_begin_cpu(const struct isp_buffer *buffer);
int isp_end_cpu(const struct isp_buffer *buffer);

/* A part of a picture, between these two; all numbers are even */
void isp_paint_black(const struct isp_buffer *picture, int x, int y, int width,
                     int height);

/*
 * Convert the raw buffer into the picture. The white balance comes from the statistics of
 * the frame before, so the first frame has wrong colours.
 */
int isp_process(struct isp *isp, unsigned int raw, unsigned int picture,
                const struct isp_exposure *exposure,
                struct isp_result *result);

#endif
