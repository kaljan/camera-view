/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    camera.c
 * @brief   Raw frames of a camera through the CSI receiver of the AM67A
 *
 * The pipeline is sensor -> cdns_csi2rx -> ticsi2rx -> video node. Its links
 * are fixed, but every subdevice must be given the same format.
 *
 * The sensor can read its pixels from the other end, which turns the picture by
 * 180 degrees at no cost. The first pixel is then a blue one instead of a red.
 */
#define _DEFAULT_SOURCE

#include "camera.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/media-bus-format.h>
#include <linux/v4l2-subdev.h>
#include <linux/videodev2.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

static int xioctl(int fd, unsigned long request, void *argument)
{
    int result;

    do {
        result = ioctl(fd, request, argument);
    } while (result < 0 && errno == EINTR);
    return result;
}

static int open_device(const char *path, int flags)
{
    int fd = open(path, flags | O_CLOEXEC);

    if (fd < 0) {
        fprintf(stderr, "%s: %s\n", path, strerror(errno));
    }
    return fd;
}

static int set_subdevice_format(int fd, const struct camera *camera)
{
    uint32_t code = camera->turned ? MEDIA_BUS_FMT_SBGGR10_1X10
                                   : MEDIA_BUS_FMT_SRGGB10_1X10;
    struct v4l2_subdev_format format = {
        .which = V4L2_SUBDEV_FORMAT_ACTIVE,
        .pad = 0,
        .format = {
            .width = (uint32_t)camera->width,
            .height = (uint32_t)camera->height,
            .code = code,
            .field = V4L2_FIELD_NONE,
        },
    };

    if (xioctl(fd, VIDIOC_SUBDEV_S_FMT, &format) < 0) {
        fprintf(stderr, "Cannot set the format of a subdevice: %s\n",
                strerror(errno));
        return -1;
    }
    if (format.format.width != (uint32_t)camera->width
        || format.format.height != (uint32_t)camera->height
        || format.format.code != code) {
        fprintf(stderr, "The camera has no %dx%d %s mode of 10 bits\n",
                camera->width, camera->height,
                camera->turned ? "BGGR" : "RGGB");
        return -1;
    }
    return 0;
}

static int configure_subdevice(const char *path, const struct camera *camera)
{
    int result;
    int fd = open_device(path, O_RDWR);

    if (fd < 0) {
        return -1;
    }
    result = set_subdevice_format(fd, camera);
    close(fd);
    return result;
}

static int configure_capture(struct camera *camera)
{
    uint32_t pixels = camera->turned ? V4L2_PIX_FMT_SBGGR10
                                     : V4L2_PIX_FMT_SRGGB10;
    struct v4l2_format format = {
        .type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
        .fmt.pix = {
            .width = (uint32_t)camera->width,
            .height = (uint32_t)camera->height,
            .pixelformat = pixels,
            .field = V4L2_FIELD_NONE,
        },
    };

    if (xioctl(camera->fd, VIDIOC_S_FMT, &format) < 0) {
        fprintf(stderr, "Cannot set the capture format: %s\n",
                strerror(errno));
        return -1;
    }
    if (format.fmt.pix.width != (uint32_t)camera->width
        || format.fmt.pix.height != (uint32_t)camera->height
        || format.fmt.pix.pixelformat != pixels) {
        fprintf(stderr, "The receiver changed the capture format\n");
        return -1;
    }
    camera->stride = format.fmt.pix.bytesperline;
    return 0;
}

int camera_allocate(struct camera *camera)
{
    /*
     * Without this flag the buffers are not cached and reading them with the
     * CPU is slow. The kernel then syncs the caches for each frame.
     */
    struct v4l2_requestbuffers request = {
        .count = CAMERA_BUFFERS,
        .type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
        .memory = V4L2_MEMORY_MMAP,
        .flags = V4L2_MEMORY_FLAG_NON_COHERENT,
    };

    if (xioctl(camera->fd, VIDIOC_REQBUFS, &request) < 0) {
        fprintf(stderr, "Cannot allocate capture buffers: %s\n",
                strerror(errno));
        return -1;
    }
    if (request.count > CAMERA_BUFFERS) {
        fprintf(stderr, "The driver wants %u capture buffers\n",
                request.count);
        return -1;
    }
    for (unsigned int i = 0; i < request.count; i++) {
        struct v4l2_buffer buffer = {
            .index = i,
            .type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
            .memory = V4L2_MEMORY_MMAP,
        };
        void *data;

        if (xioctl(camera->fd, VIDIOC_QUERYBUF, &buffer) < 0) {
            fprintf(stderr, "Cannot query a capture buffer: %s\n",
                    strerror(errno));
            return -1;
        }
        data = mmap(NULL, buffer.length, PROT_READ, MAP_SHARED, camera->fd,
                    buffer.m.offset);
        if (data == MAP_FAILED) {
            fprintf(stderr, "Cannot map a capture buffer: %s\n",
                    strerror(errno));
            return -1;
        }
        camera->buffers[i].data = data;
        camera->buffers[i].size = buffer.length;
        camera->buffer_count = i + 1;
    }
    return 0;
}

int camera_import(struct camera *camera, const int *descriptors,
                  void *const *data, size_t size)
{
    struct v4l2_requestbuffers request = {
        .count = CAMERA_BUFFERS,
        .type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
        .memory = V4L2_MEMORY_DMABUF,
    };

    if (size < camera->stride * (size_t)camera->height) {
        fprintf(stderr, "The capture buffers are too small\n");
        return -1;
    }
    if (xioctl(camera->fd, VIDIOC_REQBUFS, &request) < 0
        || request.count != CAMERA_BUFFERS) {
        fprintf(stderr, "Cannot use foreign capture buffers: %s\n",
                strerror(errno));
        return -1;
    }
    camera->imported = true;
    for (unsigned int i = 0; i < CAMERA_BUFFERS; i++) {
        camera->buffers[i].data = data[i];
        camera->buffers[i].size = size;
        camera->buffers[i].descriptor = descriptors[i];
    }
    camera->buffer_count = CAMERA_BUFFERS;
    return 0;
}

static int set_control(int fd, uint32_t id, int value, const char *name)
{
    struct v4l2_control control = { .id = id, .value = value };

    if (xioctl(fd, VIDIOC_S_CTRL, &control) < 0) {
        fprintf(stderr, "Cannot set the %s: %s\n", name, strerror(errno));
        return -1;
    }
    return 0;
}

/*
 * Before the format, which depends on it. The sensor keeps the setting of the
 * program before, so it must be set in both cases.
 */
static int turn(struct camera *camera)
{
    return set_control(camera->sensor_fd, V4L2_CID_HFLIP, camera->turned,
                       "horizontal flip") < 0
           || set_control(camera->sensor_fd, V4L2_CID_VFLIP, camera->turned,
                          "vertical flip") < 0 ? -1 : 0;
}

static int get_line_seconds(const struct camera *camera, double *seconds)
{
    struct v4l2_ext_control values[] = {
        { .id = V4L2_CID_HBLANK },
        { .id = V4L2_CID_PIXEL_RATE },
    };
    struct v4l2_ext_controls controls = {
        .which = V4L2_CTRL_WHICH_CUR_VAL,
        .count = 2,
        .controls = values,
    };

    if (xioctl(camera->sensor_fd, VIDIOC_G_EXT_CTRLS, &controls) < 0
        || values[1].value64 <= 0) {
        fprintf(stderr, "Cannot read the timing of the sensor: %s\n",
                strerror(errno));
        return -1;
    }
    *seconds = (double)(camera->width + values[0].value)
               / (double)values[1].value64;
    return 0;
}

/* By the number of empty lines after the frame */
static int set_rate(struct camera *camera)
{
    struct v4l2_queryctrl query = { .id = V4L2_CID_VBLANK };
    double line_seconds;
    int lines;

    if (get_line_seconds(camera, &line_seconds) < 0) {
        return -1;
    }
    if (xioctl(camera->sensor_fd, VIDIOC_QUERYCTRL, &query) < 0) {
        fprintf(stderr, "Cannot read the frame rate: %s\n", strerror(errno));
        return -1;
    }
    lines = (int)(1.0 / CAMERA_RATE / line_seconds + 0.5) - camera->height;
    if (lines < query.minimum) {
        lines = query.minimum;
    } else if (lines > query.maximum) {
        lines = query.maximum;
    }
    return set_control(camera->sensor_fd, query.id, lines, "frame rate");
}

int camera_open(struct camera *camera, const struct media_camera *devices,
                const struct sensor *sensor, int connector, bool turned)
{
    *camera = (struct camera){
        .sensor = sensor,
        .variant = sensor_variant(devices->name),
        .name = devices->name,
        .connector = connector,
        .fd = -1, .sensor_fd = -1, .lens_fd = -1,
        .width = sensor->width, .height = sensor->height,
        .turned = turned,
    };

    camera->sensor_fd = open_device(devices->sensor, O_RDWR);
    if (camera->sensor_fd < 0
        || turn(camera) < 0
        || set_subdevice_format(camera->sensor_fd, camera) < 0
        || set_rate(camera) < 0
        || configure_subdevice(devices->bridge, camera) < 0
        || configure_subdevice(devices->receiver, camera) < 0) {
        goto error;
    }
    if (devices->lens[0] != '\0') {
        camera->lens_fd = open_device(devices->lens, O_RDWR);
        if (camera->lens_fd < 0) {
            goto error;
        }
    }
    camera->fd = open_device(devices->capture, O_RDWR | O_NONBLOCK);
    if (camera->fd < 0 || configure_capture(camera) < 0) {
        goto error;
    }
    return 0;

error:
    camera_close(camera);
    return -1;
}

void camera_close(struct camera *camera)
{
    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;

    if (camera->fd >= 0) {
        xioctl(camera->fd, VIDIOC_STREAMOFF, &type);
        for (unsigned int i = 0;
             !camera->imported && i < camera->buffer_count; i++) {
            munmap(camera->buffers[i].data, camera->buffers[i].size);
        }
        close(camera->fd);
    }
    if (camera->sensor_fd >= 0) {
        close(camera->sensor_fd);
    }
    if (camera->lens_fd >= 0) {
        close(camera->lens_fd);     /* the lens returns to its idle place */
    }
    camera->buffer_count = 0;
    camera->fd = -1;
    camera->sensor_fd = -1;
    camera->lens_fd = -1;
}

int camera_get_timing(struct camera *camera, int *min_lines, int *max_lines,
                      double *line_seconds)
{
    struct v4l2_queryctrl query = { .id = V4L2_CID_EXPOSURE };

    if (xioctl(camera->sensor_fd, VIDIOC_QUERYCTRL, &query) < 0) {
        fprintf(stderr, "Cannot read the limits of the exposure: %s\n",
                strerror(errno));
        return -1;
    }
    *min_lines = query.minimum;
    *max_lines = query.maximum;
    return get_line_seconds(camera, line_seconds);
}

int camera_set_exposure(struct camera *camera, int lines)
{
    return set_control(camera->sensor_fd, V4L2_CID_EXPOSURE, lines,
                       "exposure");
}

int camera_set_gain(struct camera *camera, int gain)
{
    return set_control(camera->sensor_fd, V4L2_CID_ANALOGUE_GAIN, gain, "gain");
}

int camera_set_focus(struct camera *camera, int position)
{
    return set_control(camera->lens_fd, V4L2_CID_FOCUS_ABSOLUTE, position,
                       "focus");
}

int camera_start(struct camera *camera)
{
    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;

    for (unsigned int i = 0; i < camera->buffer_count; i++) {
        if (camera_release(camera, i) < 0) {
            return -1;
        }
    }
    if (xioctl(camera->fd, VIDIOC_STREAMON, &type) < 0) {
        fprintf(stderr, "Cannot start the camera: %s\n", strerror(errno));
        return -1;
    }
    return 0;
}

static uint32_t memory_type(const struct camera *camera)
{
    return camera->imported ? V4L2_MEMORY_DMABUF : V4L2_MEMORY_MMAP;
}

int camera_acquire(struct camera *camera, unsigned int *index,
                   const uint16_t **frame)
{
    struct v4l2_buffer buffer = {
        .type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
        .memory = memory_type(camera),
    };

    if (xioctl(camera->fd, VIDIOC_DQBUF, &buffer) < 0) {
        if (errno == EAGAIN) {
            return 0;
        }
        fprintf(stderr, "Cannot get a frame: %s\n", strerror(errno));
        return -1;
    }
    if (buffer.flags & V4L2_BUF_FLAG_ERROR) {
        /* A damaged frame: skip it */
        return camera_release(camera, buffer.index);
    }
    *index = buffer.index;
    *frame = camera->buffers[buffer.index].data;
    return 1;
}

int camera_release(struct camera *camera, unsigned int index)
{
    struct v4l2_buffer buffer = {
        .index = index,
        .type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
        .memory = memory_type(camera),
    };

    if (camera->imported) {
        buffer.m.fd = camera->buffers[index].descriptor;
    }
    if (xioctl(camera->fd, VIDIOC_QBUF, &buffer) < 0) {
        fprintf(stderr, "Cannot queue a capture buffer: %s\n",
                strerror(errno));
        return -1;
    }
    return 0;
}
