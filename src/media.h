/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    media.h
 * @brief   The cameras on the CSI connectors and their devices
 */
#ifndef MEDIA_H
#define MEDIA_H

#define MEDIA_CONNECTORS    2       /* CSI0 and CSI1 of the BeagleY-AI */

struct media_camera {
    char name[32];          /* of the sensor; empty: no camera here */
    char sensor[32];        /* paths of the devices, in the order of the data */
    char bridge[32];
    char receiver[32];
    char capture[32];
    char lens[32];          /* empty: the lens does not move */
};

/* One element for each connector; -1 after printing the error */
int media_find(struct media_camera cameras[MEDIA_CONNECTORS]);

#endif
