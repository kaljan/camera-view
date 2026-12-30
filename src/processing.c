/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    processing.c
 * @brief   From the frames of one camera to its picture
 */
#include "processing.h"

#include <stdio.h>
#include <string.h>

#define SHARPNESS_FRAMES    6       /* between measurements for the panel */
#define DEFAULT_EXPOSURE    30000.0 /* microseconds */
#define DEFAULT_GAIN        4.57
#define GAIN_ROUNDING       0.01
#define FIRST_FOCUS         480     /* the scene of a room is nearly sharp */

static int smaller(int a, int b)
{
    return a < b ? a : b;
}

/* One direction of the picture: a part of the frame, a part of the screen */
struct span {
    int source;
    int source_size;
    int target;
    int target_size;
};

/*
 * The middle of the frame in the middle of the screen. All numbers are even: a
 * cell of the sensor or of the colours of NV12 stays whole.
 */
static struct span place_span(int frame, int cell, int screen, double scale)
{
    int target = smaller((int)(frame / cell * scale + 0.5), screen) & ~1;
    int source = smaller((int)(target / scale + 0.5) * cell, frame) & ~1;

    return (struct span){
        .source = (frame - source) / 2 & ~1,
        .source_size = source,
        .target = (screen - target) / 2 & ~1,
        .target_size = target,
    };
}

void processing_place(const struct camera *camera,
                      const struct display_area *screen, bool fit,
                      struct processing *processing)
{
    int cell = processing->isp == NULL ? 2 : 1;
    double across = (double)screen->width * cell / camera->width;
    double down = (double)screen->height * cell / camera->height;
    double scale = (across < down) == fit ? across : down;
    struct span x;
    struct span y;

    if (processing->isp == NULL || scale > 1.0) {
        scale = 1.0;
    }
    x = place_span(camera->width, cell, screen->width, scale);
    y = place_span(camera->height, cell, screen->height, scale);
    processing->source = (struct display_area){
        x.source, y.source, x.source_size, y.source_size,
    };
    processing->target = (struct display_area){
        screen->x + x.target, screen->y + y.target,
        x.target_size, y.target_size,
    };
}

void processing_convert(const struct camera *camera,
                        const struct processing *processing,
                        const uint16_t *frame, struct display_buffer *buffer)
{
    const struct display_area *source = &processing->source;
    const struct display_area *target = &processing->target;

    convert_frame(&processing->converter,
                  frame + (size_t)source->y * camera->stride / sizeof(*frame)
                      + source->x,
                  camera->stride,
                  (uint32_t *)buffer->pixels
                      + (size_t)target->y * buffer->stride / sizeof(uint32_t)
                      + target->x,
                  buffer->stride, target->width, target->height);
}

int processing_convert_isp(const struct processing *processing,
                           struct statistics *statistics, unsigned int index,
                           unsigned int picture)
{
    struct isp_result result;

    if (isp_process(processing->isp, index, picture, &processing->taken,
                    &result) < 0) {
        return -1;
    }
    statistics->isp_seconds += result.process_us / 1e6;
    statistics->balance_seconds += result.aewb_us / 1e6;
    return 0;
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

int processing_follow(struct camera *camera, struct processing *processing,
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
    unsigned int count = processing->frames++;
    bool light = count % PROCESSING_STEP == 0;
    bool focus = focus_due(&processing->focus);
    bool sharpness = processing->by_hand && count % SHARPNESS_FRAMES == 0;
    int result;

    if (light && processing->isp == NULL) {
        convert_balance(&processing->converter, frame, camera->stride,
                        camera->width, camera->height);
    }
    if (!focus && !sharpness && !(light && processing->automatic)) {
        return 0;
    }
    if (processing->isp != NULL
        && isp_begin_cpu(isp_raw_buffer(processing->isp, index)) < 0) {
        return -1;
    }
    if (sharpness) {
        measure_sharpness(camera, processing, frame);
    }
    result = processing_follow(camera, processing, frame, light, focus);
    if (processing->isp != NULL
        && isp_end_cpu(isp_raw_buffer(processing->isp, index)) < 0) {
        return -1;
    }
    return result;
}

static int check_gain(const struct sensor *sensor, double gain)
{
    double min = sensor_gain_factor(sensor, sensor->min_gain);
    double max = sensor_gain_factor(sensor, sensor->max_gain);

    if (gain < min - GAIN_ROUNDING || gain > max + GAIN_ROUNDING) {
        fprintf(stderr, "The gain of the %s must be %.2f-%.2f\n",
                sensor->label, min, max);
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
        fprintf(stderr, "The lens of this camera does not move\n");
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
                       const struct options *options)
{
    int min_lines;
    int max_lines;

    convert_init(&processing->converter, camera->turned);
    processing->by_hand = options->statistics && camera->lens_fd < 0;
    if (prepare_focus(camera, processing, options->focus) < 0) {
        return -1;
    }
    if (camera_get_timing(camera, &min_lines, &max_lines,
                          &processing->line_seconds) < 0) {
        return -1;
    }
    processing->automatic = options->exposure < 0 && options->gain < 0;
    processing->light = !processing->automatic;
    if (!processing->automatic) {
        double exposure = options->exposure < 0 ? DEFAULT_EXPOSURE
                                                : options->exposure;
        double gain = options->gain < 0 ? DEFAULT_GAIN : options->gain;
        int lines = (int)(exposure / 1e6 / processing->line_seconds + 0.5);

        if (lines < min_lines || lines > max_lines) {
            fprintf(stderr, "The exposure must be %.0f-%.0f us\n",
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
                  (float)options->brightness / 100.0f, min_lines, max_lines,
                  processing->line_seconds);
    return apply_exposure(camera, processing, processing->exposure.lines,
                          processing->exposure.gain);
}

bool processing_ready(const struct processing *processing)
{
    return processing->light && (processing->focus.state == FOCUS_FIXED
                                 || processing->focus.state == FOCUS_WATCH);
}

/*
 * The files of a camera are in a directory with the name that its driver gives
 * the sensor, such as imx708_wide_noir: lens and filter need other settings.
 */
const struct isp_sensor *processing_settings(const struct sensor *sensor,
                                             const char *name,
                                             const struct options *options)
{
    static char directory[128];
    static char viss_file[192];
    static char aewb_file[192];
    static struct isp_sensor settings;

    if (options->settings != NULL) {
        snprintf(directory, sizeof(directory), "%s", options->settings);
    } else {
        snprintf(directory, sizeof(directory), SETTINGS "/%.*s",
                 (int)strcspn(name, " "), name);
    }
    snprintf(viss_file, sizeof(viss_file), "%s/dcc_viss_10b_%dx%d.bin",
             directory, sensor->width, sensor->height);
    snprintf(aewb_file, sizeof(aewb_file), "%s/dcc_2a_10b_%dx%d.bin",
             directory, sensor->width, sensor->height);
    settings = (struct isp_sensor){
        .dcc_id = sensor->dcc_id,
        .bits = 10,
        .viss_file = viss_file,
        .aewb_file = aewb_file,
        .blue_first = options->turned,
    };
    return &settings;
}
