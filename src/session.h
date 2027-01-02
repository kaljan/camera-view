/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    session.h
 * @brief   One camera from its devices to its pictures
 *
 * The caller waits for frames with poll(), maybe together with other devices:
 *
 *     session_open(), session_prepare(), session_start()
 *     for each poll() with session_events():
 *         session_check()    1: there may be a frame
 *         session_acquire()  1: there is one
 *         session_adjust(), session_convert()
 *         session_release()
 *     session_close()
 */
#ifndef SESSION_H
#define SESSION_H

#include <poll.h>
#include <stdbool.h>
#include <stdint.h>

#include "camera.h"
#include "converter.h"
#include "media.h"
#include "processing.h"

#define SESSION_TIMEOUT_MS  2000    /* without a frame; for poll() */

struct session {
    struct camera camera;
    struct processing processing;
    double last_frame;              /* see timing_now() */
    const uint16_t *frame;          /* raw, or NULL without one */
    unsigned int index;             /* of its buffer */
};

/* Functions return 0, or -1 after printing the error, if not told otherwise */

/* The camera on a connector; it must have a known sensor */
int session_open(struct session *session, const struct media_camera *device,
                 int connector, bool turned);

/*
 * The first exposure and focus, and the memory. Without a converter (NULL)
 * there are only raw frames. The directory has the settings of the hardware,
 * NULL: the usual one.
 */
int session_prepare(struct session *session, const struct converter_ops *ops,
                    const struct processing_settings *settings,
                    const char *directory);

int session_start(struct session *session);

/* After the users of the pictures; also if it is only half open */
void session_close(struct session *session);

/* What to wait for */
struct pollfd session_events(const struct session *session);

/* 1: call session_acquire(), 0: nothing yet, -1: the camera has stopped */
int session_check(struct session *session, short events);

/* 1: session->frame is there until session_release(), 0: it was damaged */
int session_acquire(struct session *session);
int session_release(struct session *session);

/* Exposure, white balance and focus; for each frame that is not left out */
int session_adjust(struct session *session);

int session_convert(struct session *session, unsigned int picture,
                    struct converter_result *result);

#endif
