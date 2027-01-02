/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    file.c
 * @brief   Reading small files
 */
#include "file.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "message.h"

void *file_read(const char *path, size_t max_size, size_t *size)
{
    FILE *file = fopen(path, "rb");
    void *data = NULL;
    long length;

    if (file == NULL) {
        message_errno("%s", path);
        return NULL;
    }
    if (fseek(file, 0, SEEK_END) == 0 && (length = ftell(file)) > 0
        && (size_t)length <= max_size && fseek(file, 0, SEEK_SET) == 0) {
        *size = (size_t)length;
        data = malloc(*size);
    }
    if (data != NULL && fread(data, 1, *size, file) != *size) {
        free(data);
        data = NULL;
    }
    fclose(file);
    if (data == NULL) {
        message_error("%s: cannot read the file", path);
    }
    return data;
}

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
