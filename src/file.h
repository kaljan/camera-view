/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    file.h
 * @brief   Reading small files
 */
#ifndef FILE_H
#define FILE_H

#include <stddef.h>

/* The whole file, for free(); NULL after printing the error */
void *file_read(const char *path, size_t max_size, size_t *size);

/*
 * The first line without its end, as from sysfs. The path is made from the
 * format. Returns 0, or -1 without a message: many of them may be missing.
 */
__attribute__((format(printf, 3, 4)))
int file_read_line(char *text, size_t size, const char *format, ...);

#endif
