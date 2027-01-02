/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    file.c
 * @brief   Lines of small files, as in sysfs
 */
#include "file.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

int file_read_line(char *text, size_t size, const char *format, ...)
{
    char path[128];
    va_list arguments;
    FILE *file;
    char *line;

    va_start(arguments, format);
    vsnprintf(path, sizeof(path), format, arguments);
    va_end(arguments);
    file = fopen(path, "r");
    if (file == NULL) {
        return -1;
    }
    line = fgets(text, (int)size, file);
    fclose(file);
    if (line == NULL) {
        return -1;
    }
    text[strcspn(text, "\n")] = '\0';
    return 0;
}
