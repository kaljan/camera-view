/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    vhs.h
 * @brief   Rewind to 1987
 */
#ifndef VHS_H
#define VHS_H

#include <pthread.h>
#include <semaphore.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define VHS_WIDTH_MAX   2048
#define VHS_HEADS       2
#define VHS_NOISE       65536   /* values */
#define VHS_EDGE        5       /* width of the bright side of an edge */

enum vhs_standard { VHS_OFF, VHS_PAL, VHS_SECAM, VHS_NTSC };

struct vhs_picture {
    uint8_t *luma;
    uint8_t *chroma;
    size_t stride;
    int width;
    int height;
};

/* Each head plays one half of the picture, on its own processor core */
struct vhs_head {
    struct vhs *vhs;
    int first;                      /* its lines */
    int last;
    uint32_t random;
    int wander;                     /* of the time base, in 1/256 pixels */
    uint8_t line[VHS_WIDTH_MAX];
    uint8_t soft[VHS_WIDTH_MAX + VHS_EDGE];
    int16_t colour[2][VHS_WIDTH_MAX / 2];
    int16_t before[2][VHS_WIDTH_MAX / 2];
};

/* The recorder and its tape */
struct vhs {
    enum vhs_standard standard;
    bool caption_below;             /* the upper corners are in use */
    unsigned int frames;
    int band;                       /* first line of the tracking error */
    int8_t noise[VHS_NOISE];
    struct vhs_picture picture;
    struct vhs_head heads[VHS_HEADS];
    pthread_t thread;               /* of the second head */
    sem_t start;
    sem_t done;
    bool running;
    bool stopping;
};

/* Returns 0, or -1 after printing the error; VHS_OFF needs no vhs_close() */
int vhs_open(struct vhs *vhs, enum vhs_standard standard, bool caption_below);
void vhs_close(struct vhs *vhs);

/*
 * Play a part of an NV12 picture from the tape, in place. The part begins at
 * 'luma' and 'chroma'; its width, up to VHS_WIDTH_MAX, and height are even.
 */
void vhs_play(struct vhs *vhs, const struct vhs_picture *picture);

#endif
