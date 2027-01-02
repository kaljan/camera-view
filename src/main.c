/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    main.c
 * @brief   Live picture of a CSI camera on the HDMI display
 *
 * The picture fills the screen; what does not fit is cut off equally on both
 * sides. It is never enlarged: a smaller one is in the middle. The hardware ISP
 * converts the raw frames at the full size and the display controller scales
 * them, or the CPU converts them to half the size, which is not scaled.
 * SIGINT and SIGTERM stop the program, and the console returns.
 *
 * Without the display, the program saves a raw frame of the camera to a file
 * or converts such a file on the ISP.
 */
#define _DEFAULT_SOURCE

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "camera.h"
#include "frame.h"
#include "live.h"
#include "media.h"
#include "message.h"
#include "options.h"
#include "processing.h"
#include "vpac/vpac.h"

#define SETTLE_FRAMES       240     /* a saved frame waits for them at most */
#define DEFAULT_PASSES      10

static volatile sig_atomic_t stopping;

static void stop(int signal_number)
{
    (void)signal_number;
    stopping = 1;
}

static int save_frame(const struct camera *camera,
                      const struct processing *processing, const char *path,
                      const uint16_t *frame)
{
    if (frame_save(path, frame, camera->stride, camera->width,
                   camera->height) < 0) {
        return -1;
    }
    printf("%s: %dx%d %s, 10 bits in 16; for --convert: %s", path,
           camera->width, camera->height, camera->turned ? "BGGR" : "RGGB",
           camera->turned ? "-r " : "");
    if (camera->variant[0] != '\0') {
        printf("-S " VPAC_SETTINGS "/%.*s ", (int)strcspn(camera->name, " "),
               camera->name);
    }
    printf("-e %u -g %.2f\n", processing->taken.time_us,
           processing->taken.gain / 1024.0);
    return 0;
}

/* Wait until exposure and focus are right and save one frame */
static int save_raw(struct camera *camera, struct processing *processing,
                    const char *path)
{
    int frames = 0;

    if (camera_allocate(camera) < 0 || camera_start(camera) < 0) {
        return -1;
    }
    while (!stopping) {
        struct pollfd event = { .fd = camera->fd, .events = POLLIN };
        int ready = poll(&event, 1, LIVE_TIMEOUT_MS);
        const uint16_t *frame;
        unsigned int index;
        int result;

        if (ready < 0 && errno == EINTR) {
            continue;
        }
        if (ready <= 0 || !(event.revents & POLLIN)) {
            message_error("No frames from the camera");
            return -1;
        }
        result = camera_acquire(camera, &index, &frame);
        if (result < 0) {
            return -1;
        }
        if (result == 0) {
            continue;
        }
        if (++frames >= SETTLE_FRAMES) {
            return save_frame(camera, processing, path, frame);
        }
        if (processing_follow(camera, processing, frame,
                              frames % PROCESSING_STEP == 0,
                              focus_due(&processing->focus)) < 0) {
            return -1;
        }
        if (frames % PROCESSING_STEP == 0 && processing_ready(processing)) {
            return save_frame(camera, processing, path, frame);
        }
        if (camera_release(camera, index) < 0) {
            return -1;
        }
    }
    return -1;
}

static int convert_file(const struct options *options)
{
    const struct converter_ops *ops = converter_find("vpac");
    const struct sensor *sensor = sensor_of_file(options->input);
    struct converter_settings settings;
    struct frame_exposure exposure = { .time_us = 30000, .gain = 1024 };

    if (ops == NULL) {
        return -1;
    }
    if (access(options->input, R_OK) < 0) {
        message_errno("%s", options->input);
        return -1;
    }
    if (sensor == NULL) {
        message_error("%s: not a raw frame of a known sensor", options->input);
        return -1;
    }
    if (options->exposure >= 0) {
        exposure.time_us = (unsigned int)(options->exposure + 0.5);
    }
    if (options->gain >= 0) {
        exposure.gain = (unsigned int)(options->gain * 1024.0 + 0.5);
    }
    settings = (struct converter_settings){
        .sensor = sensor,
        .name = sensor->driver,
        .width = sensor->width,
        .height = sensor->height,
        .blue_first = options->turned,
        .directory = options->settings,
    };
    return frame_convert(ops, &settings, options->input, options->output,
                         &exposure, options->passes);
}

static void list_cameras(const struct media_camera *cameras)
{
    for (int i = 0; i < MEDIA_CONNECTORS; i++) {
        const char *name = cameras[i].name;
        const struct sensor *sensor = sensor_find(name);

        printf("CSI%d: ", i);
        if (sensor != NULL) {
            printf("%s%s (%s)\n", sensor->product, sensor_variant(name),
                   sensor->label);
        } else if (name[0] != '\0') {
            printf("%s (not supported)\n", name);
        } else {
            printf("no camera\n");
        }
    }
}

static int open_camera(struct camera *camera,
                       const struct media_camera *devices, int connector,
                       bool turned)
{
    const struct sensor *sensor = sensor_find(devices->name);

    if (camera_open(camera, devices, sensor, connector, turned) < 0) {
        return -1;
    }
    printf("%s%s (%s), CSI%d\n", sensor->product, camera->variant,
           sensor->label, connector);
    fflush(stdout);
    return 0;
}

/*
 * The camera of the options or the first one that is connected, for two
 * the other one too. Returns their number, or -1 after printing the error.
 */
static int open_cameras(struct camera *cameras,
                        const struct media_camera *devices,
                        const struct options *options)
{
    int wanted = options->both ? LIVE_CAMERAS : 1;
    int first = options->connector == ANY_CONNECTOR ? 0 : options->connector;
    int count = 0;

    for (int i = 0; i < MEDIA_CONNECTORS && count < wanted; i++) {
        int connector = (first + i) % MEDIA_CONNECTORS;

        if (sensor_find(devices[connector].name) == NULL
            || (!options->both && options->connector != ANY_CONNECTOR
                && options->connector != connector)) {
            continue;
        }
        if (open_camera(&cameras[count], &devices[connector], connector,
                        options->turned) < 0) {
            break;
        }
        count++;
    }
    if (count == wanted) {
        return count;
    }
    message_error("%s", options->both ? "Not two cameras to show"
                                      : "No camera to show");
    list_cameras(devices);
    for (int i = 0; i < count; i++) {
        camera_close(&cameras[i]);
    }
    return -1;
}

/* Without the display */
static int save(struct camera *camera, const struct options *options)
{
    static struct processing processing;
    const struct processing_settings settings = options_processing(options);
    int result = -1;

    if (processing_prepare(camera, &processing, &settings) == 0) {
        result = save_raw(camera, &processing, options->save);
    }
    camera_close(camera);
    return result;
}

int main(int argc, char **argv)
{
    struct options options = {
        .connector = ANY_CONNECTOR, .exposure = -1, .gain = -1,
        .brightness = 45, .focus = -1,
        .passes = DEFAULT_PASSES,
    };
    struct media_camera devices[MEDIA_CONNECTORS];
    struct sigaction action = { .sa_handler = stop };
    struct camera cameras[LIVE_CAMERAS];
    int count;
    int result;

    printf(PROGRAM " " VERSION "\n");
    fflush(stdout);
    result = options_parse(argc, argv, &options);
    if (result != 0) {
        return result < 0 ? 2 : 0;
    }
    if (options.input != NULL) {
        return convert_file(&options) < 0 ? 1 : 0;
    }
    if (media_find(devices) < 0) {
        return 1;
    }
    if (options.list) {
        list_cameras(devices);
        return 0;
    }
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);

    count = open_cameras(cameras, devices, &options);
    if (count < 0) {
        return 1;
    }
    result = options.save != NULL ? save(&cameras[0], &options)
                                  : live_run(cameras, count, &options,
                                             &stopping);
    return result < 0 ? 1 : 0;
}
