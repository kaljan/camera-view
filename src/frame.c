/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    frame.c
 * @brief   Single frames in files, without the display
 */
#include "frame.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "message.h"

/* Copy lines between memory without gaps and a buffer which may have them */
static void copy_lines(uint8_t *to, size_t to_stride, const uint8_t *from,
                       size_t from_stride, size_t size, int lines)
{
    for (int i = 0; i < lines; i++) {
        memcpy(to + (size_t)i * to_stride, from + (size_t)i * from_stride,
               size);
    }
}

static int write_file(const char *path, const void *data, size_t size)
{
    FILE *file = fopen(path, "wb");
    size_t count;

    if (file == NULL) {
        message_errno("%s", path);
        return -1;
    }
    count = fwrite(data, 1, size, file);
    if (fclose(file) != 0 || count != size) {
        message_error("%s: cannot write the file", path);
        return -1;
    }
    return 0;
}

int frame_save(const char *path, const struct rawcam_picture *picture)
{
    bool nv12 = picture->format == RAWCAM_NV12;
    size_t line = (size_t)picture->width * (nv12 ? 1 : sizeof(uint16_t));
    size_t size = line * (size_t)picture->height;
    size_t whole = nv12 ? size + size / 2 : size;
    uint8_t *data = malloc(whole);
    int result = -1;

    if (data == NULL) {
        message_errno("malloc");
        return -1;
    }
    if (rawcam_begin_cpu(picture) == 0) {
        const uint8_t *pixels = picture->data;

        copy_lines(data, line, pixels, picture->stride, line,
                   picture->height);
        if (nv12) {
            copy_lines(data + size, line, pixels + picture->uv_offset,
                       picture->stride, line, picture->height / 2);
        }
        result = rawcam_end_cpu(picture);
    }
    if (result == 0) {
        result = write_file(path, data, whole);
    }
    free(data);
    return result;
}

static void print_pass(int pass, const struct rawcam_state *state)
{
    printf("pass %d: ISP %.2f ms, white balance %.2f ms;"
           " R %.2f G %.2f B %.2f, %u K\n",
           pass, state->process_ms, state->balance_ms, state->red,
           state->green, state->blue, state->temperature);
}

int frame_convert(const struct rawcam_settings *settings, const char *output,
                  int passes)
{
    rawcam_t *camera = rawcam_open(settings);
    const struct rawcam_picture *last = NULL;
    int result = -1;

    if (camera == NULL || rawcam_start(camera) < 0) {
        goto done;
    }
    for (int i = 0; i < passes; i++) {
        const struct rawcam_picture *picture;
        struct rawcam_state state;

        if (rawcam_get(camera, &picture) != 1) {
            goto done;
        }
        /* Not earlier: so the pictures take turns, as with a camera */
        rawcam_unref(last);
        last = picture;
        rawcam_get_state(camera, &state);
        print_pass(i + 1, &state);
    }
    result = frame_save(output, last);

done:
    rawcam_close(camera);
    return result;
}
