/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    processing.c
 * @brief   From the frames of one camera to its picture
 */
#include "processing.h"


#include "message.h"

#define STEP                5       /* frames between steps of the exposure */
#define SHARPNESS_FRAMES    6       /* between measurements for the panel */
#define DEFAULT_EXPOSURE    30000.0 /* microseconds */
#define DEFAULT_GAIN        4.57
#define GAIN_ROUNDING       0.01
#define FIRST_FOCUS         480     /* the scene of a room is nearly sharp */

/* The camera writes into the memory of the converter, or into its own */
static int share_frames(struct camera *camera, struct converter *converter)
{
    struct buffer *raw = converter->raw;
    int descriptors[CAMERA_BUFFERS];
    void *data[CAMERA_BUFFERS];

    _Static_assert(CAMERA_BUFFERS == CONVERTER_RAW_BUFFERS, "one for each");
    if (raw->data == NULL) {
        if (camera_allocate(camera) < 0) {
            return -1;
        }
        for (unsigned int i = 0; i < camera->buffer_count; i++) {
            raw[i] = (struct buffer){
                .data = camera->buffers[i].data,
                .size = camera->buffers[i].size,
                .fd = -1,
                .stride = camera->stride,
            };
        }
        return 0;
    }
    if (raw->stride != camera->stride) {
        message_error("The lines of the camera and of the conversion differ");
        return -1;
    }
    for (int i = 0; i < CAMERA_BUFFERS; i++) {
        descriptors[i] = raw[i].fd;
        data[i] = raw[i].data;
    }
    return camera_import(camera, descriptors, data, raw->size);
}

int processing_open(struct camera *camera, struct processing *processing,
                    const struct converter_ops *ops, const char *directory)
{
    const struct converter_settings settings = {
        .sensor = camera->sensor,
        .name = camera->name,
        .width = camera->width,
        .height = camera->height,
        .blue_first = camera->turned,
        .directory = directory,
    };

    processing->converter = converter_open(ops, &settings);
    return processing->converter == NULL ? -1
               : share_frames(camera, processing->converter);
}

int processing_convert(struct processing *processing, unsigned int index,
                       unsigned int picture, struct converter_result *result)
{
    return converter_process(processing->converter, index, picture,
                             &processing->taken, result);
}

static int apply_exposure(struct camera *camera,
                          struct processing *processing, int lines, int gain)
{
    if (camera_set_exposure(camera, lines) < 0
        || camera_set_gain(camera, gain) < 0) {
        return -1;
    }
    processing->taken.time_us =
        (unsigned int)(lines * processing->line_seconds * 1e6 + 0.5);
    processing->taken.gain =
        (unsigned int)(sensor_gain_factor(camera->sensor, gain) * 1024.0f);
    return 0;
}

/* 1: the exposure is right for this frame, 0: it was changed */
static int follow_light(struct camera *camera, struct processing *processing,
                        const uint16_t *frame)
{
    float brightness = exposure_measure(frame, camera->stride, camera->width,
                                        camera->height);

    if (!exposure_update(&processing->exposure, brightness)) {
        return 1;
    }
    return apply_exposure(camera, processing, processing->exposure.lines,
                          processing->exposure.gain);
}

static void measure_sharpness(const struct camera *camera,
                              struct processing *processing,
                              const uint16_t *frame)
{
    struct sharpness *sharpness = &processing->sharpness;

    sharpness->now = focus_measure(frame, camera->stride, camera->width,
                                   camera->height);
    if (sharpness->now > sharpness->best && processing->light) {
        sharpness->best = sharpness->now;
    }
    processing->sharpness_new = true;
}

static int follow(struct camera *camera, struct processing *processing,
                  const uint16_t *frame, bool light, bool focus)
{
    struct focus *lens = &processing->focus;

    if (light && processing->automatic && !focus_searching(lens)) {
        int result = follow_light(camera, processing, frame);

        if (result < 0) {
            return -1;
        }
        processing->light = result == 1;
    }
    if (focus && focus_update(lens, focus_measure(frame, camera->stride,
                                                  camera->width,
                                                  camera->height),
                              processing->light)) {
        return camera_set_focus(camera, lens->position);
    }
    return 0;
}

int processing_adjust(struct camera *camera, struct processing *processing,
                      unsigned int index, const uint16_t *frame)
{
    const struct buffer *raw = processing->converter == NULL ? NULL
                                   : &processing->converter->raw[index];
    unsigned int count = processing->frames++;
    bool light = count % STEP == 0;
    bool focus = focus_due(&processing->focus);
    bool sharpness = processing->by_hand && count % SHARPNESS_FRAMES == 0;
    int result;

    if (!focus && !sharpness && !(light && processing->automatic)) {
        return 0;
    }
    if (raw != NULL && buffer_begin_cpu(raw) < 0) {
        return -1;
    }
    if (sharpness) {
        measure_sharpness(camera, processing, frame);
    }
    result = follow(camera, processing, frame, light, focus);
    return raw != NULL && buffer_end_cpu(raw) < 0 ? -1 : result;
}

static int check_gain(const struct sensor *sensor, double gain)
{
    double min = sensor_gain_factor(sensor, sensor->min_gain);
    double max = sensor_gain_factor(sensor, sensor->max_gain);

    if (gain < min - GAIN_ROUNDING || gain > max + GAIN_ROUNDING) {
        message_error("The gain of the %s must be %.2f-%.2f", sensor->label,
                      min, max);
        return -1;
    }
    return 0;
}

static int prepare_focus(struct camera *camera, struct processing *processing,
                         int position)
{
    if (camera->lens_fd < 0) {
        if (position < 0) {
            return 0;
        }
        message_error("The lens of this camera does not move");
        return -1;
    }
    if (position < 0) {
        position = FIRST_FOCUS;
        focus_init(&processing->focus, camera->sensor, position);
    }
    processing->focus.position = position;
    return camera_set_focus(camera, position);
}

int processing_prepare(struct camera *camera, struct processing *processing,
                       const struct processing_settings *settings)
{
    int min_lines;
    int max_lines;

    processing->by_hand = settings->sharpness && camera->lens_fd < 0;
    if (prepare_focus(camera, processing, settings->focus) < 0) {
        return -1;
    }
    if (camera_get_timing(camera, &min_lines, &max_lines,
                          &processing->line_seconds) < 0) {
        return -1;
    }
    processing->automatic = settings->exposure < 0 && settings->gain < 0;
    processing->light = !processing->automatic;
    if (!processing->automatic) {
        double exposure = settings->exposure < 0 ? DEFAULT_EXPOSURE
                                                : settings->exposure;
        double gain = settings->gain < 0 ? DEFAULT_GAIN : settings->gain;
        int lines = (int)(exposure / 1e6 / processing->line_seconds + 0.5);

        if (lines < min_lines || lines > max_lines) {
            message_error("The exposure must be %.0f-%.0f us",
                          min_lines * processing->line_seconds * 1e6,
                          max_lines * processing->line_seconds * 1e6);
            return -1;
        }
        if (check_gain(camera->sensor, gain) < 0) {
            return -1;
        }
        return apply_exposure(camera, processing, lines,
                              sensor_gain_code(camera->sensor, (float)gain));
    }
    exposure_init(&processing->exposure, camera->sensor,
                  (float)settings->brightness / 100.0f, min_lines, max_lines,
                  processing->line_seconds);
    return apply_exposure(camera, processing, processing->exposure.lines,
                          processing->exposure.gain);
}

bool processing_ready(const struct processing *processing)
{
    return processing->frames >= STEP && processing->light
           && (processing->focus.state == FOCUS_FIXED
               || processing->focus.state == FOCUS_WATCH);
}
