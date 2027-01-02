/* SPDX-License-Identifier: GPL-2.0-only */
/**
 * @file    check.h
 * @brief   Checks for the tests: print what is wrong and go on
 */
#ifndef CHECK_H
#define CHECK_H

#include <math.h>
#include <stdio.h>

static int check_failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
            check_failures++; \
        } \
    } while (0)

#define CHECK_NEAR(value, expected, tolerance) \
    do { \
        double check_value = (value); \
        double check_expected = (expected); \
        if (!(fabs(check_value - check_expected) <= (tolerance))) { \
            fprintf(stderr, "%s:%d: %s is %g, not %g\n", __FILE__, __LINE__, \
                    #value, check_value, check_expected); \
            check_failures++; \
        } \
    } while (0)

/* At the end of main() */
#define CHECK_RESULT() (check_failures == 0 ? 0 : 1)

#endif
