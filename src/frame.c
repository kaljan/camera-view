/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    frame.c
 * @brief   Single frames in files, without the display
 */
#include "frame.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Copy lines between memory without gaps and a buffer which may have them */
static void copy_lines(uint8_t *to, size_t to_stride, const uint8_t *from,
                       size_t from_stride, size_t size, int lines)
{
    for (int i = 0; i < lines; i++) {
        memcpy(to + (size_t)i * to_stride, from + (size_t)i * from_stride,
               size);
    }
}

static int read_file(const char *path, void *data, size_t size)
{
    FILE *file = fopen(path, "rb");
    size_t count;
    int more;

    if (file == NULL) {
        perror(path);
        return -1;
    }
    count = fread(data, 1, size, file);
    more = fgetc(file) != EOF;
    fclose(file);
    if (count != size || more) {
        fprintf(stderr, "%s: not a raw frame of %zu bytes\n", path, size);
        return -1;
    }
    return 0;
}

static int write_file(const char *path, const void *data, size_t size)
{
    FILE *file = fopen(path, "wb");
    size_t count;

    if (file == NULL) {
        perror(path);
        return -1;
    }
    count = fwrite(data, 1, size, file);
    if (fclose(file) != 0 || count != size) {
        fprintf(stderr, "%s: cannot write the file\n", path);
        return -1;
    }
    return 0;
}

int frame_save(const char *path, const uint16_t *raw, size_t stride,
               int width, int height)
{
    size_t line = (size_t)width * sizeof(*raw);
    uint8_t *data = malloc(line * (size_t)height);
    int result;

    if (data == NULL) {
        perror("malloc");
        return -1;
    }
    copy_lines(data, line, (const uint8_t *)raw, stride, line, height);
    result = write_file(path, data, line * (size_t)height);
    free(data);
    return result;
}

static int load(const struct isp_buffer *buffer, const uint16_t *raw,
                int width, int height)
{
    size_t line = (size_t)width * sizeof(*raw);

    if (isp_begin_cpu(buffer) < 0) {
        return -1;
    }
    copy_lines(buffer->data, buffer->stride, (const uint8_t *)raw, line, line,
               height);
    return isp_end_cpu(buffer);
}

static int store(const struct isp_buffer *buffer, uint8_t *nv12, int width,
                 int height)
{
    const uint8_t *data = buffer->data;
    size_t line = (size_t)width;

    if (isp_begin_cpu(buffer) < 0) {
        return -1;
    }
    copy_lines(nv12, line, data, buffer->stride, line, height);
    copy_lines(nv12 + line * (size_t)height, line, data + buffer->uv_offset,
               buffer->stride, line, height / 2);
    return isp_end_cpu(buffer);
}

static void print_pass(int pass, const struct isp_result *values,
                       bool blue_first)
{
    printf("pass %d: ISP %.2f ms, white balance %.2f ms;"
           " R %.2f G %.2f B %.2f, %u K\n",
           pass, values->process_us / 1000.0, values->aewb_us / 1000.0,
           values->wb_gains[blue_first ? 3 : 0] / 512.0,
           values->wb_gains[1] / 512.0,
           values->wb_gains[blue_first ? 0 : 3] / 512.0,
           values->color_temperature);
}

/* All buffers in turn, as with a camera */
static int process(struct isp *isp, const struct isp_exposure *exposure,
                   int passes, bool blue_first, unsigned int *last)
{
    for (int i = 0; i < passes; i++) {
        struct isp_result values;

        *last = (unsigned int)i % ISP_PICTURES;
        if (isp_process(isp, (unsigned int)i % ISP_RAW_BUFFERS, *last,
                        exposure, &values) < 0) {
            return -1;
        }
        print_pass(i + 1, &values, blue_first);
    }
    return 0;
}

int frame_convert(const struct isp_sensor *sensor, int width, int height,
                  const char *input, const char *output,
                  const struct isp_exposure *exposure, int passes)
{
    size_t pixels = (size_t)width * (size_t)height;
    size_t raw_size = pixels * sizeof(uint16_t);
    size_t nv12_size = pixels * 3 / 2;
    uint16_t *raw = malloc(raw_size);
    uint8_t *nv12 = malloc(nv12_size);
    struct isp *isp = NULL;
    unsigned int last = 0;
    int result = -1;

    if (raw == NULL || nv12 == NULL) {
        perror("malloc");
        goto done;
    }
    if (read_file(input, raw, raw_size) < 0) {
        goto done;
    }
    isp = isp_open(sensor, width, height);
    if (isp == NULL) {
        goto done;
    }
    for (unsigned int i = 0; i < ISP_RAW_BUFFERS; i++) {
        if (load(isp_raw_buffer(isp, i), raw, width, height) < 0) {
            goto done;
        }
    }
    if (process(isp, exposure, passes, sensor->blue_first, &last) == 0
        && store(isp_picture(isp, last), nv12, width, height) == 0) {
        result = write_file(output, nv12, nv12_size);
    }

done:
    isp_close(isp);
    free(nv12);
    free(raw);
    return result;
}
