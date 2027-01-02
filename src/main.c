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

#include <rawcam.h>

#include "frame.h"
#include "live.h"
#include "message.h"
#include "options.h"

#define SETTLE_FRAMES       240     /* a saved frame waits for them at most */

static volatile sig_atomic_t stopping;

static void stop(int signal_number)
{
    (void)signal_number;
    stopping = 1;
}

static int save_frame(const rawcam_t *camera,
                      const struct rawcam_picture *picture,
                      const struct rawcam_state *state,
                      const struct options *options)
{
    const struct rawcam_info *info = rawcam_get_info(camera);
    bool turned = options->camera.turned;

    if (frame_save(options->save, picture) < 0) {
        return -1;
    }
    printf("%s: %dx%d %s, 10 bits in 16; for --convert: %s", options->save,
           picture->width, picture->height, turned ? "BGGR" : "RGGB",
           turned ? "-r " : "");
    if (info->variant[0] != '\0') {
        printf("-S " RAWCAM_ISP_SETTINGS "/%.*s ",
               (int)strcspn(info->device, " "), info->device);
    }
    printf("-e %.0f -g %.2f\n", state->exposure, state->gain);
    return 0;
}

/* Wait until exposure and focus are right and save one frame */
static int save_raw(rawcam_t *camera, const struct options *options)
{
    while (!stopping) {
        struct pollfd event = { .fd = rawcam_fd(camera), .events = POLLIN };
        const struct rawcam_picture *picture;
        struct rawcam_state state;
        int result;

        if (poll(&event, 1, LIVE_TIMEOUT_MS) < 0) {
            if (errno == EINTR) {
                continue;
            }
            message_errno("poll");
            return -1;
        }
        result = rawcam_get(camera, &picture);
        if (result < 0) {
            return -1;
        }
        if (result == 0) {
            continue;
        }
        rawcam_get_state(camera, &state);
        if (state.frames >= SETTLE_FRAMES
            || (state.light_ready && state.focus_ready)) {
            result = save_frame(camera, picture, &state, options);
            rawcam_unref(picture);
            return result;
        }
        rawcam_unref(picture);
    }
    return -1;
}

/* "Camera Module 3 Wide NoIR (IMX708)" */
static void print_camera(const struct rawcam_info *camera)
{
    printf("%s%s%s (%s)", camera->product,
           camera->variant[0] != '\0' ? " " : "", camera->variant,
           camera->sensor);
}

static void list_cameras(const struct rawcam_info *cameras)
{
    for (int i = 0; i < RAWCAM_CONNECTORS; i++) {
        printf("CSI%d: ", i);
        if (cameras[i].sensor[0] != '\0') {
            print_camera(&cameras[i]);
            printf("\n");
        } else if (cameras[i].device[0] != '\0') {
            printf("%s (not supported)\n", cameras[i].device);
        } else {
            printf("no camera\n");
        }
    }
}

/*
 * The camera of the options or the first one that is connected, for two
 * the other one too. Returns their number, or -1 after printing the error.
 */
static int choose_cameras(const struct rawcam_info *cameras,
                          const struct options *options,
                          int connectors[LIVE_CAMERAS])
{
    int chosen = options->camera.connector;
    int wanted = options->both ? LIVE_CAMERAS : 1;
    int first = chosen == ANY_CONNECTOR ? 0 : chosen;
    int count = 0;

    for (int i = 0; i < RAWCAM_CONNECTORS && count < wanted; i++) {
        int connector = (first + i) % RAWCAM_CONNECTORS;

        if (cameras[connector].sensor[0] != '\0'
            && (options->both || chosen == ANY_CONNECTOR
                || chosen == connector)) {
            connectors[count++] = connector;
        }
    }
    if (count == wanted) {
        return count;
    }
    message_error("%s", options->both ? "Not two cameras to show"
                                      : "No camera to show");
    list_cameras(cameras);
    return -1;
}

static int open_cameras(rawcam_t **cameras, const struct rawcam_info *found,
                        const int *connectors, int count,
                        const struct options *options)
{
    struct rawcam_settings settings = options->camera;

    for (int i = 0; i < count; i++) {
        settings.connector = connectors[i];
        print_camera(&found[connectors[i]]);
        printf(", CSI%d\n", connectors[i]);
        fflush(stdout);
        cameras[i] = rawcam_open(&settings);
        if (cameras[i] == NULL) {
            return -1;
        }
    }
    return 0;
}

static int run(rawcam_t **cameras, int count, const struct options *options)
{
    if (options->save == NULL) {
        return live_run(cameras, count, options, &stopping);
    }
    return rawcam_start(cameras[0]) < 0 ? -1 : save_raw(cameras[0], options);
}

int main(int argc, char **argv)
{
    rawcam_t *cameras[LIVE_CAMERAS] = { NULL };
    int connectors[LIVE_CAMERAS];
    struct options options;
    struct rawcam_info found[RAWCAM_CONNECTORS];
    struct sigaction action = { .sa_handler = stop };
    int count;
    int result;

    printf(PROGRAM " " VERSION "\n");
    fflush(stdout);
    result = options_parse(argc, argv, &options);
    if (result != 0) {
        return result < 0 ? 2 : 0;
    }
    if (options.camera.file != NULL) {
        return frame_convert(&options.camera, options.output,
                             options.passes) < 0 ? 1 : 0;
    }
    if (rawcam_list(found) < 0) {
        return 1;
    }
    if (options.list) {
        list_cameras(found);
        return 0;
    }
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);

    count = choose_cameras(found, &options, connectors);
    if (count < 0) {
        return 1;
    }
    result = open_cameras(cameras, found, connectors, count, &options);
    if (result == 0) {
        result = run(cameras, count, &options);
    }
    for (int i = 0; i < count; i++) {
        rawcam_close(cameras[i]);
    }
    return result < 0 ? 1 : 0;
}
