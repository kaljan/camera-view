/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    buffer.h
 * @brief   Memory that the devices and the CPU share without copies
 */
#ifndef BUFFER_H
#define BUFFER_H

#include <stddef.h>

enum picture_format {
    PICTURE_NV12,                   /* BT.601, full range */
    PICTURE_XRGB,                   /* 32 bits, blue first in the memory */
};

/*
 * Other devices use it through the descriptor (DMA-BUF). The CPU may touch the
 * data only between buffer_begin_cpu() and buffer_end_cpu(), which do nothing
 * for memory without a descriptor.
 */
struct buffer {
    void *data;
    size_t size;
    int fd;                         /* -1: no other device but the camera */
    size_t stride;                  /* bytes of a line */
    size_t uv_offset;               /* of NV12: here UV follows Y */
};

/* Functions return 0, or -1 after printing the error */

/* In one piece, as the devices need it; filled with zeros */
int buffer_allocate(struct buffer *buffer, size_t stride, int lines);

/* Only for the memory of buffer_allocate(); nothing if it has none */
void buffer_free(struct buffer *buffer);

int buffer_begin_cpu(const struct buffer *buffer);
int buffer_end_cpu(const struct buffer *buffer);

/* A part of an NV12 picture, between these two; all numbers are even */
void buffer_paint_black(const struct buffer *picture, int x, int y, int width,
                        int height);

#endif
