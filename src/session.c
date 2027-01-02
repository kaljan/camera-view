/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    session.c
 * @brief   One camera from its devices to its pictures
 */
#include "session.h"

#include <stddef.h>

#include "message.h"
#include "sensor.h"
#include "timing.h"

int session_open(struct session *session, const struct media_camera *device,
                 int connector, bool turned)
{
    const struct sensor *sensor = sensor_find(device->name);

    *session = (struct session){
        .camera = { .fd = -1, .sensor_fd = -1, .lens_fd = -1 },
    };
    if (sensor == NULL) {
        message_error("No known camera on CSI%d", connector);
        return -1;
    }
    return camera_open(&session->camera, device, sensor, connector, turned);
}

int session_prepare(struct session *session, const struct converter_ops *ops,
                    const struct processing_settings *settings,
                    const char *directory)
{
    struct camera *camera = &session->camera;

    if (processing_prepare(camera, &session->processing, settings) < 0) {
        return -1;
    }
    return ops == NULL ? camera_allocate(camera)
                       : processing_open(camera, &session->processing, ops,
                                         directory);
}

int session_start(struct session *session)
{
    session->last_frame = timing_now();
    return camera_start(&session->camera);
}

void session_close(struct session *session)
{
    camera_close(&session->camera);
    converter_close(session->processing.converter);
    session->processing.converter = NULL;
}

struct pollfd session_events(const struct session *session)
{
    return (struct pollfd){ .fd = session->camera.fd, .events = POLLIN };
}

int session_check(struct session *session, short events)
{
    int connector = session->camera.connector;

    if (events & (POLLERR | POLLHUP | POLLNVAL)) {
        message_error("The camera on CSI%d stopped", connector);
        return -1;
    }
    if (events & POLLIN) {
        session->last_frame = timing_now();
        return 1;
    }
    if (timing_now() - session->last_frame > SESSION_TIMEOUT_MS / 1000.0) {
        message_error("No frames from the camera on CSI%d", connector);
        return -1;
    }
    return 0;
}

int session_acquire(struct session *session)
{
    return camera_acquire(&session->camera, &session->index, &session->frame);
}

int session_release(struct session *session)
{
    session->frame = NULL;
    return camera_release(&session->camera, session->index);
}

int session_adjust(struct session *session)
{
    return processing_adjust(&session->camera, &session->processing,
                             session->index, session->frame);
}

int session_convert(struct session *session, unsigned int picture,
                    struct converter_result *result)
{
    return processing_convert(&session->processing, session->index, picture,
                              result);
}
