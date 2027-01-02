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
#include "sensor.h"
#include "session.h"
#include "vpac/vpac.h"

#define SETTLE_FRAMES       240     /* a saved frame waits for them at most */

static volatile sig_atomic_t stopping;

static void stop(int signal_number)
{
    (void)signal_number;
    stopping = 1;
}

static int save_frame(const struct session *session, const char *path)
{
    const struct camera *camera = &session->camera;
    const struct frame_exposure *taken = &session->processing.taken;

    if (frame_save(path, session->frame, camera->stride, camera->width,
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
    printf("-e %u -g %.2f\n", taken->time_us, taken->gain / 1024.0);
    return 0;
}

/* Wait until exposure and focus are right and save one frame */
static int save_raw(struct session *session, const char *path)
{
    int frames = 0;

    while (!stopping) {
        struct pollfd event = session_events(session);
        int result;

        if (poll(&event, 1, SESSION_TIMEOUT_MS) < 0) {
            if (errno == EINTR) {
                continue;
            }
            message_errno("poll");
            return -1;
        }
        result = session_check(session, event.revents);
        if (result == 1) {
            result = session_acquire(session);
        }
        if (result < 0) {
            return -1;
        }
        if (result == 0) {
            continue;
        }
        if (session_adjust(session) < 0) {
            return -1;
        }
        if (++frames >= SETTLE_FRAMES
            || processing_ready(&session->processing)) {
            return save_frame(session, path);
        }
        if (session_release(session) < 0) {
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
    if (options->processing.exposure >= 0) {
        exposure.time_us = (unsigned int)(options->processing.exposure + 0.5);
    }
    if (options->processing.gain >= 0) {
        exposure.gain = (unsigned int)(options->processing.gain * 1024.0 + 0.5);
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

static void print_camera(const struct camera *camera)
{
    printf("%s%s (%s), CSI%d\n", camera->sensor->product, camera->variant,
           camera->sensor->label, camera->connector);
    fflush(stdout);
}

/*
 * The camera of the options or the first one that is connected, for two
 * the other one too. Returns their number, or -1 after printing the error.
 */
static int open_cameras(struct session *sessions,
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
        if (session_open(&sessions[count], &devices[connector], connector,
                         options->turned) < 0) {
            break;
        }
        print_camera(&sessions[count].camera);
        count++;
    }
    if (count == wanted) {
        return count;
    }
    message_error("%s", options->both ? "Not two cameras to show"
                                      : "No camera to show");
    list_cameras(devices);
    for (int i = 0; i < count; i++) {
        session_close(&sessions[i]);
    }
    return -1;
}

/* Without the display */
static int save(struct session *session, const struct options *options)
{
    int result = -1;

    if (session_prepare(session, NULL, &options->processing, NULL) == 0
        && session_start(session) == 0) {
        result = save_raw(session, options->save);
    }
    session_close(session);
    return result;
}

int main(int argc, char **argv)
{
    static struct session sessions[LIVE_CAMERAS];
    struct options options;
    struct media_camera devices[MEDIA_CONNECTORS];
    struct sigaction action = { .sa_handler = stop };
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

    count = open_cameras(sessions, devices, &options);
    if (count < 0) {
        return 1;
    }
    result = options.save != NULL ? save(&sessions[0], &options)
                                  : live_run(sessions, count, &options,
                                             &stopping);
    return result < 0 ? 1 : 0;
}
