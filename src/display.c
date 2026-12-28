/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    display.c
 * @brief   Pictures on the whole screen through DRM/KMS
 *
 * The first plane of the controller cannot scale. Video goes to another one,
 * above the black picture of the first.
 */
#define _DEFAULT_SOURCE

#include "display.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include <drm_fourcc.h>
#include <xf86drm.h>

#define CARDS_MAX   8

static int find_crtc(struct display *display, const drmModeRes *resources,
                     const drmModeConnector *connector)
{
    for (int i = 0; i < connector->count_encoders; i++) {
        drmModeEncoder *encoder = drmModeGetEncoder(display->fd,
                                                    connector->encoders[i]);

        if (encoder == NULL) {
            continue;
        }
        for (int j = 0; j < resources->count_crtcs; j++) {
            if (encoder->possible_crtcs & (1u << j)) {
                display->crtc = resources->crtcs[j];
                drmModeFreeEncoder(encoder);
                return 0;
            }
        }
        drmModeFreeEncoder(encoder);
    }
    return -1;
}

/* Find a connected display of the open card and its preferred mode */
static int find_output(struct display *display)
{
    drmModeRes *resources = drmModeGetResources(display->fd);
    int result = -1;

    if (resources == NULL) {
        return -1;
    }
    for (int i = 0; result < 0 && i < resources->count_connectors; i++) {
        drmModeConnector *connector =
            drmModeGetConnector(display->fd, resources->connectors[i]);

        if (connector == NULL) {
            continue;
        }
        if (connector->connection == DRM_MODE_CONNECTED
            && connector->count_modes > 0
            && find_crtc(display, resources, connector) == 0) {
            display->connector = connector->connector_id;
            display->mode = connector->modes[0];
            for (int j = 0; j < connector->count_modes; j++) {
                if (connector->modes[j].type & DRM_MODE_TYPE_PREFERRED) {
                    display->mode = connector->modes[j];
                    break;
                }
            }
            result = 0;
        }
        drmModeFreeConnector(connector);
    }
    drmModeFreeResources(resources);
    return result;
}

static int open_card(struct display *display)
{
    for (int i = 0; i < CARDS_MAX; i++) {
        char path[32];

        snprintf(path, sizeof(path), "/dev/dri/card%d", i);
        display->fd = open(path, O_RDWR | O_CLOEXEC | O_NONBLOCK);
        if (display->fd < 0) {
            if (errno != ENOENT) {
                fprintf(stderr, "%s: %s\n", path, strerror(errno));
            }
            continue;
        }
        if (find_output(display) == 0) {
            return 0;
        }
        close(display->fd);
        display->fd = -1;
    }
    fprintf(stderr, "No connected display found\n");
    return -1;
}

/* The handles in the buffer; the picture is in one piece of memory */
static int add_framebuffer(struct display *display,
                           struct display_buffer *buffer, uint32_t width,
                           uint32_t height, uint32_t format, uint32_t stride,
                           uint32_t uv_offset)
{
    int planes = format == DRM_FORMAT_NV12 ? 2 : 1;
    uint32_t handles[4] = { 0 };
    uint32_t strides[4] = { 0 };
    uint32_t offsets[4] = { 0, uv_offset };

    for (int i = 0; i < planes; i++) {
        handles[i] = buffer->handle;
        strides[i] = stride;
    }
    if (drmModeAddFB2(display->fd, width, height, format, handles, strides,
                      offsets, &buffer->framebuffer, 0) != 0) {
        fprintf(stderr, "Cannot add a framebuffer: %s\n", strerror(errno));
        return -1;
    }
    return 0;
}

static int create_buffer(struct display *display,
                         struct display_buffer *buffer)
{
    uint32_t stride;
    uint64_t size;
    uint64_t offset;
    void *pixels;

    if (drmModeCreateDumbBuffer(display->fd, display->mode.hdisplay,
                                display->mode.vdisplay, 32, 0,
                                &buffer->handle, &stride, &size) != 0) {
        fprintf(stderr, "Cannot create a display buffer: %s\n",
                strerror(errno));
        return -1;
    }
    buffer->stride = stride;
    if (add_framebuffer(display, buffer, display->mode.hdisplay,
                        display->mode.vdisplay, DRM_FORMAT_XRGB8888, stride,
                        0) < 0) {
        return -1;
    }
    if (drmModeMapDumbBuffer(display->fd, buffer->handle, &offset) != 0) {
        fprintf(stderr, "Cannot map a display buffer: %s\n",
                strerror(errno));
        return -1;
    }
    pixels = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, display->fd,
                  (off_t)offset);
    if (pixels == MAP_FAILED) {
        fprintf(stderr, "Cannot map a display buffer: %s\n",
                strerror(errno));
        return -1;
    }
    buffer->pixels = pixels;
    buffer->size = size;
    memset(pixels, 0, size);
    return 0;
}

/* Use a picture in the memory of another device */
static int import_buffer(struct display *display,
                         struct display_buffer *buffer, int width, int height,
                         const struct display_picture *picture)
{
    if (drmPrimeFDToHandle(display->fd, picture->fd, &buffer->handle) != 0) {
        fprintf(stderr, "Cannot use a foreign buffer: %s\n",
                strerror(errno));
        return -1;
    }
    return add_framebuffer(display, buffer, (uint32_t)width,
                           (uint32_t)height, DRM_FORMAT_NV12,
                           (uint32_t)picture->stride,
                           (uint32_t)picture->uv_offset);
}

static void destroy_buffer(struct display *display,
                           struct display_buffer *buffer)
{
    if (buffer->pixels != NULL) {
        munmap(buffer->pixels, buffer->size);
    }
    if (buffer->framebuffer != 0) {
        drmModeRmFB(display->fd, buffer->framebuffer);
    }
    if (buffer->handle != 0) {
        drmCloseBufferHandle(display->fd, buffer->handle);
    }
}

int display_open(struct display *display)
{
    *display = (struct display){ .fd = -1, .back = 1 };

    if (open_card(display) < 0) {
        return -1;
    }
    for (int i = 0; i < DISPLAY_BUFFERS; i++) {
        if (create_buffer(display, &display->buffers[i]) < 0) {
            goto error;
        }
    }
    if (drmModeSetCrtc(display->fd, display->crtc,
                       display->buffers[0].framebuffer, 0, 0,
                       &display->connector, 1, &display->mode) != 0) {
        fprintf(stderr, "Cannot take the screen: %s\n", strerror(errno));
        goto error;
    }
    return 0;

error:
    display_close(display);
    return -1;
}

/* 0: the object has no such property */
static uint32_t find_property(int fd, uint32_t plane, const char *name,
                              const char *choice, uint64_t *value)
{
    drmModeObjectProperties *list =
        drmModeObjectGetProperties(fd, plane, DRM_MODE_OBJECT_PLANE);
    uint32_t result = 0;

    if (list == NULL) {
        return 0;
    }
    for (uint32_t i = 0; result == 0 && i < list->count_props; i++) {
        drmModePropertyRes *property = drmModeGetProperty(fd, list->props[i]);

        if (property == NULL) {
            continue;
        }
        if (strcmp(property->name, name) == 0) {
            if (choice == NULL) {
                result = property->prop_id;
            }
            for (int j = 0; choice != NULL && j < property->count_enums; j++) {
                if (strcmp(property->enums[j].name, choice) == 0) {
                    *value = property->enums[j].value;
                    result = property->prop_id;
                }
            }
        }
        drmModeFreeProperty(property);
    }
    drmModeFreeObjectProperties(list);
    return result;
}

/* Everything about the video plane, for a commit */
static drmModeAtomicReq *describe_video(struct display *display,
                                        uint32_t plane,
                                        const struct display_area *source,
                                        const struct display_area *target)
{
    const struct {
        const char *name;
        const char *choice;     /* of an enumeration, instead of the value */
        uint64_t value;
    } settings[] = {
        { "FB_ID", NULL, display->video[0].framebuffer },
        { "CRTC_ID", NULL, display->crtc },
        /* The source has 16 bits after the point */
        { "SRC_X", NULL, (uint64_t)source->x << 16 },
        { "SRC_Y", NULL, (uint64_t)source->y << 16 },
        { "SRC_W", NULL, (uint64_t)source->width << 16 },
        { "SRC_H", NULL, (uint64_t)source->height << 16 },
        { "CRTC_X", NULL, (uint64_t)target->x },
        { "CRTC_Y", NULL, (uint64_t)target->y },
        { "CRTC_W", NULL, (uint64_t)target->width },
        { "CRTC_H", NULL, (uint64_t)target->height },
        { "COLOR_ENCODING", "ITU-R BT.601 YCbCr", 0 },
        { "COLOR_RANGE", "YCbCr full range", 0 },
    };
    drmModeAtomicReq *request = drmModeAtomicAlloc();

    if (request == NULL) {
        return NULL;
    }
    for (size_t i = 0; i < sizeof(settings) / sizeof(settings[0]); i++) {
        uint64_t value = settings[i].value;
        uint32_t property = find_property(display->fd, plane,
                                          settings[i].name,
                                          settings[i].choice, &value);

        if (property == 0
            || drmModeAtomicAddProperty(request, plane, property,
                                        value) < 0) {
            drmModeAtomicFree(request);
            return NULL;
        }
    }
    return request;
}

/* The first plane that accepts the video; the driver knows its limits */
static int start_video(struct display *display,
                       const struct display_area *source,
                       const struct display_area *target)
{
    drmModePlaneRes *planes = drmModeGetPlaneResources(display->fd);
    int result = -1;

    if (planes == NULL) {
        return -1;
    }
    for (uint32_t i = 0; result < 0 && i < planes->count_planes; i++) {
        uint32_t plane = planes->planes[i];
        drmModeAtomicReq *request = describe_video(display, plane, source,
                                                   target);

        if (request == NULL) {
            continue;
        }
        if (drmModeAtomicCommit(display->fd, request,
                                DRM_MODE_ATOMIC_TEST_ONLY, NULL) == 0
            && drmModeAtomicCommit(display->fd, request, 0, NULL) == 0) {
            display->plane = plane;
            display->plane_fb_id = find_property(display->fd, plane, "FB_ID",
                                                 NULL, NULL);
            result = 0;
        }
        drmModeAtomicFree(request);
    }
    drmModeFreePlaneResources(planes);
    return result;
}

int display_open_video(struct display *display, int width, int height,
                       const struct display_picture *pictures,
                       const struct display_area *source,
                       const struct display_area *target)
{
    if (drmSetClientCap(display->fd, DRM_CLIENT_CAP_ATOMIC, 1) != 0) {
        fprintf(stderr, "The display driver has no atomic mode setting\n");
        return -1;
    }
    for (int i = 0; i < DISPLAY_BUFFERS; i++) {
        if (import_buffer(display, &display->video[i], width, height,
                          &pictures[i]) < 0) {
            return -1;
        }
    }
    if (start_video(display, source, target) < 0) {
        fprintf(stderr, "The display cannot show NV12 of %dx%d as %dx%d\n",
                source->width, source->height, target->width,
                target->height);
        return -1;
    }
    return 0;
}

void display_close(struct display *display)
{
    if (display->fd < 0) {
        return;
    }
    for (int i = 0; i < DISPLAY_BUFFERS; i++) {
        destroy_buffer(display, &display->video[i]);
        destroy_buffer(display, &display->buffers[i]);
    }
    close(display->fd);
    display->fd = -1;
}

struct display_buffer *display_back(struct display *display)
{
    return display->plane != 0 ? &display->video[display->back]
                               : &display->buffers[display->back];
}

/* Change only the buffer of the video plane */
static int flip_video(struct display *display)
{
    drmModeAtomicReq *request = drmModeAtomicAlloc();
    int result = -1;

    if (request == NULL) {
        return -1;
    }
    if (drmModeAtomicAddProperty(request, display->plane,
                                 display->plane_fb_id,
                                 display_back(display)->framebuffer) >= 0) {
        result = drmModeAtomicCommit(display->fd, request,
                                     DRM_MODE_ATOMIC_NONBLOCK
                                         | DRM_MODE_PAGE_FLIP_EVENT,
                                     display);
    }
    drmModeAtomicFree(request);
    return result;
}

int display_flip(struct display *display)
{
    int result = display->plane != 0
                     ? flip_video(display)
                     : drmModePageFlip(display->fd, display->crtc,
                                       display_back(display)->framebuffer,
                                       DRM_MODE_PAGE_FLIP_EVENT, display);

    if (result != 0) {
        fprintf(stderr, "Cannot show a picture: %s\n", strerror(errno));
        return -1;
    }
    display->flip_pending = true;
    return 0;
}

static void flipped(int fd, unsigned int sequence, unsigned int seconds,
                    unsigned int microseconds, void *data)
{
    struct display *display = data;

    (void)fd;
    (void)sequence;
    (void)seconds;
    (void)microseconds;
    display->flip_pending = false;
    display->back = !display->back;
}

int display_handle_events(struct display *display)
{
    drmEventContext context = {
        .version = 2,
        .page_flip_handler = flipped,
    };

    if (drmHandleEvent(display->fd, &context) != 0) {
        fprintf(stderr, "Cannot read the display events: %s\n",
                strerror(errno));
        return -1;
    }
    return 0;
}
