/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    display.c
 * @brief   Pictures on the whole screen through DRM/KMS
 *
 * The first plane of the controller cannot scale. The picture goes to another
 * one, above the black background of the first. A panel takes the plane that is
 * left, and the order of the planes is changed if it would be below the
 * picture.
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

#include "message.h"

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
                message_errno("%s", path);
            }
            continue;
        }
        if (find_output(display) == 0) {
            return 0;
        }
        close(display->fd);
        display->fd = -1;
    }
    message_error("No connected display found");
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
        message_errno("Cannot add a framebuffer");
        return -1;
    }
    return 0;
}

static int create_buffer(struct display *display,
                         struct display_buffer *buffer, uint32_t width,
                         uint32_t height, uint32_t format)
{
    uint32_t stride;
    uint64_t size;
    uint64_t offset;
    void *pixels;

    if (drmModeCreateDumbBuffer(display->fd, width, height, 32, 0,
                                &buffer->handle, &stride, &size) != 0) {
        message_errno("Cannot create a display buffer");
        return -1;
    }
    buffer->stride = stride;
    if (add_framebuffer(display, buffer, width, height, format, stride,
                        0) < 0) {
        return -1;
    }
    if (drmModeMapDumbBuffer(display->fd, buffer->handle, &offset) != 0) {
        message_errno("Cannot map a display buffer");
        return -1;
    }
    pixels = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, display->fd,
                  (off_t)offset);
    if (pixels == MAP_FAILED) {
        message_errno("Cannot map a display buffer");
        return -1;
    }
    buffer->pixels = pixels;
    buffer->size = size;
    memset(pixels, 0, size);
    return 0;
}

/* Use a picture in the memory of another device */
static int import_buffer(struct display *display,
                         struct display_buffer *buffer, uint32_t format,
                         const struct rawcam_picture *picture)
{
    if (drmPrimeFDToHandle(display->fd, picture->fd, &buffer->handle) != 0) {
        message_errno("Cannot use a foreign buffer");
        return -1;
    }
    buffer->memory = picture->memory;
    return add_framebuffer(display, buffer, (uint32_t)picture->width,
                           (uint32_t)picture->height, format,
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
    *buffer = (struct display_buffer){ 0 };
}

static uint32_t find_format(const struct rawcam_picture *picture)
{
    return picture->format == RAWCAM_NV12 ? DRM_FORMAT_NV12
                                          : DRM_FORMAT_XRGB8888;
}

/* The buffer of a picture, which may be a new one with an old index */
static struct display_buffer *find_buffer(struct display *display,
                                          const struct rawcam_picture *picture)
{
    struct display_buffer *buffer = &display->video[picture->index];

    if (buffer->memory == picture->memory) {
        return buffer;
    }
    destroy_buffer(display, buffer);
    return import_buffer(display, buffer, find_format(picture),
                         picture) < 0 ? NULL : buffer;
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

/* The choice of an enumeration is used instead of the value, unless NULL */
static int add_property(struct display *display, drmModeAtomicReq *request,
                        uint32_t plane, const char *name, const char *choice,
                        uint64_t value)
{
    uint32_t property = find_property(display->fd, plane, name, choice,
                                      &value);

    return property == 0
           || drmModeAtomicAddProperty(request, plane, property,
                                       value) < 0 ? -1 : 0;
}

/* A part of a buffer in an area of the screen */
static int add_plane(struct display *display, drmModeAtomicReq *request,
                     uint32_t plane, const struct display_buffer *buffer,
                     const struct rawcam_area *source,
                     const struct rawcam_area *target)
{
    const struct {
        const char *name;
        uint64_t value;
    } settings[] = {
        { "FB_ID", buffer->framebuffer },
        { "CRTC_ID", display->crtc },
        /* The source has 16 bits after the point */
        { "SRC_X", (uint64_t)source->x << 16 },
        { "SRC_Y", (uint64_t)source->y << 16 },
        { "SRC_W", (uint64_t)source->width << 16 },
        { "SRC_H", (uint64_t)source->height << 16 },
        { "CRTC_X", (uint64_t)target->x },
        { "CRTC_Y", (uint64_t)target->y },
        { "CRTC_W", (uint64_t)target->width },
        { "CRTC_H", (uint64_t)target->height },
    };

    for (size_t i = 0; i < sizeof(settings) / sizeof(settings[0]); i++) {
        if (add_property(display, request, plane, settings[i].name, NULL,
                         settings[i].value) < 0) {
            return -1;
        }
    }
    return 0;
}

static int add_order(struct display *display, drmModeAtomicReq *request,
                     uint32_t lower, uint32_t upper)
{
    return add_property(display, request, lower, "zpos", NULL, 0) < 0
           || add_property(display, request, upper, "zpos", NULL,
                           1) < 0 ? -1 : 0;
}

/* The driver knows the limits of its planes */
static int commit(struct display *display, drmModeAtomicReq *request)
{
    return drmModeAtomicCommit(display->fd, request,
                               DRM_MODE_ATOMIC_TEST_ONLY, NULL) != 0
           || drmModeAtomicCommit(display->fd, request, 0, NULL) != 0
               ? -1 : 0;
}

static int show_video(struct display *display, uint32_t plane,
                      const struct rawcam_area *source,
                      const struct rawcam_area *target)
{
    drmModeAtomicReq *request = drmModeAtomicAlloc();
    int result = -1;

    if (request != NULL
        && add_plane(display, request, plane, &display->video[0], source,
                     target) == 0
        && add_property(display, request, plane, "COLOR_ENCODING",
                        "ITU-R BT.601 YCbCr", 0) == 0
        && add_property(display, request, plane, "COLOR_RANGE",
                        "YCbCr full range", 0) == 0
        && add_order(display, request, display->primary, plane) == 0) {
        result = commit(display, request);
    }
    drmModeAtomicFree(request);
    return result;
}

static int show_panel(struct display *display, uint32_t plane,
                      const struct rawcam_area *target)
{
    const struct rawcam_area source = {
        .width = target->width, .height = target->height,
    };
    drmModeAtomicReq *request = drmModeAtomicAlloc();
    int result = -1;

    if (request != NULL
        && add_plane(display, request, plane, &display->panel[0], &source,
                     target) == 0
        && add_property(display, request, plane, "pixel blend mode",
                        "Coverage", 0) == 0
        && add_order(display, request, display->plane, plane) == 0) {
        result = commit(display, request);
    }
    drmModeAtomicFree(request);
    return result;
}

/* The first plane is the one that shows the first buffer */
static int find_primary(struct display *display)
{
    drmModePlaneRes *planes = drmModeGetPlaneResources(display->fd);

    for (uint32_t i = 0; planes != NULL && i < planes->count_planes; i++) {
        drmModePlane *plane = drmModeGetPlane(display->fd, planes->planes[i]);

        if (plane != NULL
            && plane->fb_id == display->background.framebuffer) {
            display->primary = plane->plane_id;
        }
        drmModeFreePlane(plane);
    }
    drmModeFreePlaneResources(planes);
    return display->primary == 0 ? -1 : 0;
}

/* The first plane besides the one in use that accepts the content */
static uint32_t find_plane(struct display *display,
                           const struct rawcam_area *source,
                           const struct rawcam_area *target)
{
    drmModePlaneRes *planes = drmModeGetPlaneResources(display->fd);
    uint32_t result = 0;

    for (uint32_t i = 0;
         planes != NULL && result == 0 && i < planes->count_planes; i++) {
        uint32_t plane = planes->planes[i];

        if (plane != display->plane
            && (source != NULL
                    ? show_video(display, plane, source, target)
                    : show_panel(display, plane, target)) == 0) {
            result = plane;
        }
    }
    drmModeFreePlaneResources(planes);
    return result;
}

int display_open(struct display *display)
{
    *display = (struct display){ .fd = -1 };

    if (open_card(display) < 0) {
        return -1;
    }
    if (create_buffer(display, &display->background, display->mode.hdisplay,
                      display->mode.vdisplay, DRM_FORMAT_XRGB8888) < 0) {
        goto error;
    }
    if (drmModeSetCrtc(display->fd, display->crtc,
                       display->background.framebuffer, 0, 0,
                       &display->connector, 1, &display->mode) != 0) {
        message_errno("Cannot take the screen");
        goto error;
    }
    if (drmSetClientCap(display->fd, DRM_CLIENT_CAP_ATOMIC, 1) != 0
        || find_primary(display) < 0) {
        message_error("The display driver has no atomic mode setting");
        goto error;
    }
    display->plane = display->primary;
    display->fb_property = find_property(display->fd, display->plane, "FB_ID",
                                         NULL, NULL);
    return 0;

error:
    display_close(display);
    return -1;
}

int display_open_video(struct display *display,
                       const struct rawcam_picture *const *pictures, int count,
                       const struct rawcam_area *source,
                       const struct rawcam_area *target)
{
    uint32_t plane;

    if (count > DISPLAY_PICTURES) {
        message_error("Too many pictures for the display");
        return -1;
    }
    for (int i = 0; i < count; i++) {
        if (find_buffer(display, pictures[i]) == NULL) {
            return -1;
        }
    }
    display->pictures = count;
    plane = find_plane(display, source, target);
    if (plane == 0) {
        message_error("The display cannot show %s of %dx%d as %dx%d",
                      pictures[0]->format == RAWCAM_NV12 ? "NV12" : "XRGB",
                      source->width, source->height, target->width,
                      target->height);
        return -1;
    }
    display->plane = plane;
    return 0;
}

static bool is_used(const struct rawcam_picture *picture, int index)
{
    return picture != NULL && picture->index == (unsigned int)index;
}

void display_set_pictures(struct display *display, int count)
{
    display->pictures = count;
    for (int i = count; i < DISPLAY_PICTURES; i++) {
        if (!is_used(display->shown, i) && !is_used(display->next, i)) {
            destroy_buffer(display, &display->video[i]);
        }
    }
}

int display_open_panel(struct display *display,
                       const struct rawcam_area *target)
{
    for (int i = 0; i < DISPLAY_PANELS; i++) {
        if (create_buffer(display, &display->panel[i],
                          (uint32_t)target->width, (uint32_t)target->height,
                          DRM_FORMAT_ARGB8888) < 0) {
            return -1;
        }
    }
    display->panel_back = 1;
    display->panel_plane = find_plane(display, NULL, target);
    if (display->panel_plane == 0) {
        message_error("The display cannot show a panel of %dx%d", target->width,
                      target->height);
        return -1;
    }
    return 0;
}

/* The order of the planes stays after the program: put it back */
static void restore_order(struct display *display)
{
    drmModeAtomicReq *request = drmModeAtomicAlloc();

    if (request != NULL
        && add_order(display, request, display->primary,
                     display->plane) == 0) {
        commit(display, request);
    }
    drmModeAtomicFree(request);
}

void display_close(struct display *display)
{
    if (display->fd < 0) {
        return;
    }
    if (display->panel_plane != 0 && display->plane != display->primary) {
        restore_order(display);
    }
    for (int i = 0; i < DISPLAY_PANELS; i++) {
        destroy_buffer(display, &display->panel[i]);
    }
    for (int i = 0; i < DISPLAY_PICTURES; i++) {
        destroy_buffer(display, &display->video[i]);
    }
    rawcam_unref(display->shown);
    rawcam_unref(display->next);
    display->shown = NULL;
    display->next = NULL;
    destroy_buffer(display, &display->background);
    close(display->fd);
    display->fd = -1;
}

struct display_buffer *display_panel(struct display *display)
{
    return &display->panel[display->panel_back];
}

/* Change only the buffers */
int display_flip(struct display *display,
                 const struct rawcam_picture *picture)
{
    const struct display_buffer *buffer = find_buffer(display, picture);
    drmModeAtomicReq *request;
    int result = -1;

    if (buffer == NULL) {
        return -1;
    }
    request = drmModeAtomicAlloc();
    if (request != NULL
        && drmModeAtomicAddProperty(request, display->plane,
                                    display->fb_property,
                                    buffer->framebuffer) >= 0
        && (!display->panel_drawn
            || drmModeAtomicAddProperty(request, display->panel_plane,
                                        display->fb_property,
                                        display_panel(display)->framebuffer)
                   >= 0)) {
        result = drmModeAtomicCommit(display->fd, request,
                                     DRM_MODE_ATOMIC_NONBLOCK
                                         | DRM_MODE_PAGE_FLIP_EVENT,
                                     display);
    }
    drmModeAtomicFree(request);
    if (result != 0) {
        message_errno("Cannot show a picture");
        return -1;
    }
    if (display->panel_drawn) {
        display->panel_back = !display->panel_back;
        display->panel_drawn = false;
    }
    rawcam_ref(picture);
    display->next = picture;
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
    if (display->shown != NULL
        && display->shown->index >= (unsigned int)display->pictures
        && display->shown != display->next) {
        destroy_buffer(display, &display->video[display->shown->index]);
    }
    rawcam_unref(display->shown);
    display->shown = display->next;
    display->next = NULL;
}

int display_handle_events(struct display *display)
{
    drmEventContext context = {
        .version = 2,
        .page_flip_handler = flipped,
    };

    if (drmHandleEvent(display->fd, &context) != 0) {
        message_errno("Cannot read the display events");
        return -1;
    }
    return 0;
}
