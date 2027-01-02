/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    timing.c
 * @brief   Time for measurements
 */
#define _DEFAULT_SOURCE

#include "timing.h"

#include <time.h>

#include "timing.h"

double timing_now(void)
{
    struct timespec time;

    clock_gettime(CLOCK_MONOTONIC, &time);
    return (double)time.tv_sec + (double)time.tv_nsec / 1e9;
}
