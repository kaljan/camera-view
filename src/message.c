/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    message.c
 * @brief   Errors for the user, as text
 */
#include "message.h"

#include <errno.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

static void print(const char *format, va_list arguments, const char *reason)
{
    vfprintf(stderr, format, arguments);
    if (reason != NULL) {
        fprintf(stderr, ": %s", reason);
    }
    fputc('\n', stderr);
}

void message_error(const char *format, ...)
{
    va_list arguments;

    va_start(arguments, format);
    print(format, arguments, NULL);
    va_end(arguments);
}

void message_errno(const char *format, ...)
{
    int error = errno;
    va_list arguments;

    va_start(arguments, format);
    print(format, arguments, strerror(error));
    va_end(arguments);
    errno = error;
}
