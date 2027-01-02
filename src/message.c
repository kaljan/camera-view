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

#define TEXT_SIZE   512     /* a longer message is cut */

static void print(const char *text)
{
    fprintf(stderr, "%s\n", text);
}

static message_handler *current = print;

void message_set_handler(message_handler *handler)
{
    current = handler != NULL ? handler : print;
}

void message_error(const char *format, ...)
{
    char text[TEXT_SIZE];
    va_list arguments;

    va_start(arguments, format);
    vsnprintf(text, sizeof(text), format, arguments);
    va_end(arguments);
    current(text);
}

void message_errno(const char *format, ...)
{
    int error = errno;
    char text[TEXT_SIZE];
    size_t length;
    va_list arguments;

    va_start(arguments, format);
    vsnprintf(text, sizeof(text), format, arguments);
    va_end(arguments);
    length = strlen(text);
    snprintf(text + length, sizeof(text) - length, ": %s", strerror(error));
    current(text);
    errno = error;
}
