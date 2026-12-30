/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    live.c
 * @brief   Live picture of one camera or two on the display
 *
 * One camera: a frame goes to the display as soon as it is converted. With the
 * ISP the display cuts and scales the picture.
 *
 * Two cameras are not synchronous, and the display can scale only one picture.
 * So the last frames of both are put together into one picture, once for each
 * pair of new frames: once for each frame would double the work. If one camera
 * is late or slower, the other one does not wait longer than for one frame.
 * One camera goes this way too, if the picture is changed before it is shown.
 */
#define _DEFAULT_SOURCE

#include "live.h"

#include <errno.h>
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "display.h"
#include "isp.h"
#include "mosaic.h"
#include "panel.h"
#include "processing.h"
#include "statistics.h"
#include "vhs.h"

#define REPORT_SECONDS      5.0
#define PANEL_SECONDS       1.0
#define PANEL_MARGIN        16      /* to the corner of the screen */

/* A camera and its part of the screen */
struct view {
    struct camera *camera;
    struct processing processing;
    struct display_area screen;
    struct statistics statistics;
    struct statistics reported;
    struct viewer viewer;
    struct panel panel;
    double last_frame;
    /* Only with two cameras */
    const uint16_t *frame;          /* kept for the CPU, or NULL */
    unsigned int index;             /* of its buffer */
    bool fresh;                     /* not on the display yet */
    bool overdue;                   /* another one was lost by waiting */
};

struct live {
    struct display display;
    struct mosaic *mosaic;          /* composed with the ISP, or NULL */
    struct display_area area;       /* of the screen, for all views */
    struct vhs vhs;
    struct view views[LIVE_CAMERAS];
    int count;
    int panels;                     /* of the first views */
    bool window;                    /* the second view is above the first */
    bool isp;
    bool composed;                  /* not directly from the ISP */
    double start;
};

static double now(void)
{
    struct timespec time;

    clock_gettime(CLOCK_MONOTONIC, &time);
    return (double)time.tv_sec + (double)time.tv_nsec / 1e9;
}

/* true: the panel has changed */
static bool draw_panel(struct view *view)
{
    struct processing *processing = &view->processing;
    struct viewer *viewer = &view->viewer;
    const struct settings settings = {
        &processing->taken, &processing->focus, &processing->sharpness,
    };

    if (view->statistics.seconds - viewer->last.seconds >= PANEL_SECONDS) {
        statistics_draw(&view->panel, &view->statistics, viewer, &settings,
                        processing->isp != NULL);
    } else if (processing->sharpness_new && viewer->last.shown > 0) {
        statistics_draw_focus(&view->panel, viewer, &settings);
    } else {
        return false;
    }
    processing->sharpness_new = false;
    return true;
}

/* The display shows them together with the next picture */
static void update_panels(struct live *live)
{
    struct display_buffer *buffer = display_panel(&live->display);
    bool changed = false;

    for (int i = 0; i < live->panels; i++) {
        changed |= draw_panel(&live->views[i]);
    }
    for (int i = 0; changed && i < live->panels; i++) {
        panel_copy(&live->views[i].panel,
                   (uint32_t *)buffer->pixels + live->views[i].screen.x,
                   buffer->stride);
    }
    live->display.panel_drawn |= changed;
}

static void report(struct view *view, bool with_name)
{
    const struct statistics *total = &view->statistics;
    struct statistics *last = &view->reported;
    const struct processing *processing = &view->processing;

    if (total->seconds - last->seconds < REPORT_SECONDS) {
        return;
    }
    if (with_name) {
        printf("CSI%d: ", view->camera->connector);
    }
    statistics_print(total, last, processing->isp != NULL);
    if (processing->automatic) {
        printf("exposure %u us, gain %.2f\n", processing->taken.time_us,
               processing->taken.gain / 1024.0);
    }
    if (processing->focus.state != FOCUS_FIXED) {
        printf("focus %d%s\n", processing->focus.position,
               processing->focus.state == FOCUS_WATCH ? "" : ", searching");
    }
    fflush(stdout);
}

/* Convert the frame of the only camera and show it */
static int show(struct live *live, struct view *view, unsigned int index,
                const uint16_t *frame)
{
    struct processing *processing = &view->processing;
    struct display *display = &live->display;

    if (processing_adjust(view->camera, processing, index, frame) < 0) {
        return -1;
    }
    if (!live->isp) {
        processing_convert(view->camera, processing, frame,
                           display_back(display));
    } else if (processing_convert_isp(processing, &view->statistics, index,
                                      (unsigned int)display->back) < 0) {
        return -1;
    }
    view->statistics.shown++;
    return display_flip(display);
}

/*
 * A frame for the common picture. The ISP converts it at once; for the CPU it
 * is kept, because it may be needed again with the next one of the other camera.
 */
static int take(struct live *live, struct view *view, unsigned int index,
                const uint16_t *frame)
{
    struct processing *processing = &view->processing;

    if (view->fresh) {
        view->statistics.dropped++;
        view->overdue = true;
    }
    view->fresh = true;
    if (processing_adjust(view->camera, processing, index, frame) < 0) {
        return -1;
    }
    if (live->isp) {
        return processing_convert_isp(processing, &view->statistics, index,
                                      0);
    }
    return 0;
}

/* Give the frame back, or with 'keep' the one before */
static int release(struct view *view, unsigned int index,
                   const uint16_t *frame, bool keep)
{
    unsigned int old = view->index;
    bool had_old = view->frame != NULL;

    if (!keep) {
        return camera_release(view->camera, index);
    }
    view->frame = frame;
    view->index = index;
    return had_old ? camera_release(view->camera, old) : 0;
}

/* Take the frame that is ready, if any */
static int handle_frame(struct live *live, struct view *view)
{
    bool alone = !live->composed;
    const uint16_t *frame;
    unsigned int index;
    int result = camera_acquire(view->camera, &index, &frame);

    if (result <= 0) {
        return result;
    }
    result = 0;
    if (alone && live->display.flip_pending) {
        view->statistics.dropped++;
    } else {
        double start;

        if (alone && live->display.panel_plane != 0) {
            update_panels(live);
        }
        start = now();
        result = alone ? show(live, view, index, frame)
                       : take(live, view, index, frame);
        view->statistics.convert_seconds += now() - start;
    }
    if (release(view, index, frame, !alone && !live->isp) < 0) {
        return -1;
    }
    return result;
}

static bool must_compose(const struct live *live)
{
    bool all_fresh = true;
    bool overdue = false;

    for (int i = 0; i < live->count; i++) {
        all_fresh &= live->views[i].fresh;
        overdue |= live->views[i].overdue;
    }
    return !live->display.flip_pending && (all_fresh || overdue);
}

/*
 * The bars beside the pictures: the scaler does not write there, so they would
 * be played from the tape again and again. Before the window, it may be there.
 */
static int clean_bars(const struct live *live,
                      const struct isp_buffer *buffer)
{
    if (isp_begin_cpu(buffer) < 0) {
        return -1;
    }
    for (int i = 0; i < (live->window ? 1 : live->count); i++) {
        const struct display_area *all = &live->views[i].screen;
        const struct display_area *used = &live->views[i].processing.target;
        int right = used->x + used->width;
        int bottom = used->y + used->height;

        isp_paint_black(buffer, all->x, all->y, all->width, used->y - all->y);
        isp_paint_black(buffer, all->x, bottom, all->width,
                        all->y + all->height - bottom);
        isp_paint_black(buffer, all->x, used->y, used->x - all->x,
                        used->height);
        isp_paint_black(buffer, right, used->y, all->x + all->width - right,
                        used->height);
    }
    return isp_end_cpu(buffer);
}

static int play_tape(struct live *live, const struct isp_buffer *buffer)
{
    const struct display_area *area = &live->area;
    uint8_t *pixels = buffer->data;
    const struct vhs_picture picture = {
        .luma = pixels + (size_t)area->y * buffer->stride + area->x,
        .chroma = pixels + buffer->uv_offset
                  + (size_t)area->y / 2 * buffer->stride + area->x,
        .stride = buffer->stride,
        .width = area->width,
        .height = area->height,
    };

    if (isp_begin_cpu(buffer) < 0) {
        return -1;
    }
    vhs_play(&live->vhs, &picture);
    return isp_end_cpu(buffer);
}

/* Put the last frames together, if it is time */
static int compose(struct live *live)
{
    struct display *display = &live->display;
    double start;
    double seconds;

    if (!must_compose(live)) {
        return 0;
    }
    if (display->panel_plane != 0) {
        update_panels(live);
    }
    start = now();
    if (live->isp) {
        unsigned int back = (unsigned int)display->back;
        const struct isp_buffer *buffer = mosaic_picture(live->mosaic, back);
        bool tape = live->vhs.standard != VHS_OFF;

        if ((tape && clean_bars(live, buffer) < 0)
            || mosaic_compose(live->mosaic, back) < 0
            || (tape && play_tape(live, buffer) < 0)) {
            return -1;
        }
    } else {
        for (int i = 0; i < live->count; i++) {
            struct view *view = &live->views[i];

            if (view->frame != NULL) {
                processing_convert(view->camera, &view->processing,
                                   view->frame, display_back(display));
            }
        }
    }
    /* It is the work for both, and counts for those with a new frame */
    seconds = now() - start;
    for (int i = 0; i < live->count; i++) {
        struct view *view = &live->views[i];

        if (view->fresh) {
            view->statistics.convert_seconds += seconds;
            view->statistics.compose_seconds += seconds;
            view->statistics.shown++;
            view->fresh = false;
            view->overdue = false;
        }
    }
    return display_flip(display);
}

static int handle_camera(struct live *live, struct view *view, short events)
{
    if (events & (POLLERR | POLLHUP | POLLNVAL)) {
        fprintf(stderr, "The camera on CSI%d stopped\n",
                view->camera->connector);
        return -1;
    }
    if (events & POLLIN) {
        view->last_frame = now();
        view->statistics.seconds = view->last_frame - live->start;
        return handle_frame(live, view);
    }
    if (now() - view->last_frame > LIVE_TIMEOUT_MS / 1000.0) {
        fprintf(stderr, "No frames from the camera on CSI%d\n",
                view->camera->connector);
        return -1;
    }
    return 0;
}

static int run(struct live *live, bool verbose,
               const volatile sig_atomic_t *stopping)
{
    live->start = now();
    for (int i = 0; i < live->count; i++) {
        live->views[i].last_frame = live->start;
        board_load(&live->views[i].viewer.load);
    }

    while (!*stopping) {
        struct pollfd events[1 + LIVE_CAMERAS] = {
            { .fd = live->display.fd, .events = POLLIN },
        };

        for (int i = 0; i < live->count; i++) {
            events[1 + i] = (struct pollfd){
                .fd = live->views[i].camera->fd, .events = POLLIN,
            };
        }
        if (poll(events, (nfds_t)(1 + live->count), LIVE_TIMEOUT_MS) < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("poll");
            return -1;
        }
        /* First the display: it frees the buffer for the frame */
        if (events[0].revents != 0
            && display_handle_events(&live->display) < 0) {
            return -1;
        }
        for (int i = 0; i < live->count; i++) {
            if (handle_camera(live, &live->views[i],
                              events[1 + i].revents) < 0) {
                return -1;
            }
        }
        if (live->composed && compose(live) < 0) {
            return -1;
        }
        for (int i = 0; verbose && i < live->count; i++) {
            report(&live->views[i], live->count > 1);
        }
    }
    return 0;
}

/* The camera writes into the memory of the ISP */
static int share_with_camera(struct camera *camera, const struct isp *isp)
{
    int descriptors[CAMERA_BUFFERS];
    void *data[CAMERA_BUFFERS];
    const struct isp_buffer *buffer = NULL;

    _Static_assert(CAMERA_BUFFERS == ISP_RAW_BUFFERS, "one for each");
    for (unsigned int i = 0; i < CAMERA_BUFFERS; i++) {
        buffer = isp_raw_buffer(isp, i);
        descriptors[i] = buffer->fd;
        data[i] = buffer->data;
    }
    if (buffer->stride != camera->stride) {
        fprintf(stderr, "The lines of the camera and of the ISP differ\n");
        return -1;
    }
    return camera_import(camera, descriptors, data, buffer->size);
}

/* The display reads from the memory of the ISP or of the scaler */
static int share_with_display(struct live *live, int width, int height,
                              const struct display_area *source,
                              const struct display_area *target)
{
    struct display_picture pictures[DISPLAY_BUFFERS];

    _Static_assert(DISPLAY_BUFFERS == ISP_PICTURES, "one for each");
    for (unsigned int i = 0; i < DISPLAY_BUFFERS; i++) {
        const struct isp_buffer *buffer =
            live->mosaic != NULL ? mosaic_picture(live->mosaic, i)
                                 : isp_picture(live->views[0].processing.isp,
                                               i);

        pictures[i] = (struct display_picture){
            .fd = buffer->fd,
            .stride = buffer->stride,
            .uv_offset = buffer->uv_offset,
        };
    }
    return display_open_video(&live->display, width, height, pictures, source,
                              target);
}

/* The memory of the camera, and the ISP that works in it */
static int open_view(struct view *view, const struct options *options)
{
    struct camera *camera = view->camera;

    if (processing_prepare(camera, &view->processing, options) < 0) {
        return -1;
    }
    if (!options->isp) {
        return camera_allocate(camera);
    }
    view->processing.isp = isp_open(
        processing_settings(camera->sensor, camera->name, options),
        camera->width, camera->height);
    return view->processing.isp == NULL ? -1
               : share_with_camera(camera, view->processing.isp);
}

/* The screen of an old television in the middle, it has 4:3 */
static void narrow_area(struct display_area *area)
{
    int width = area->height * 4 / 3 & ~1;

    if (width < area->width) {
        area->x = (area->width - width) / 2 & ~1;
        area->width = width;
    }
}

/* The window has the same distances to the sides of a narrower area */
static struct display_area place_window(const struct live *live,
                                        const struct display_area *window)
{
    const struct display_area *area = &live->area;
    int room = live->display.mode.hdisplay - window->width;
    struct display_area place = *window;

    if (place.width > area->width) {
        place.width = area->width;
    }
    place.x = room == 0 ? 0 : window->x * (area->width - place.width) / room;
    place.x = area->x + (place.x & ~1);
    return place;
}

static int place_views(struct live *live, const struct options *options)
{
    const struct display_area *window = &options->window;
    int screen_width = live->display.mode.hdisplay;
    int screen_height = live->display.mode.vdisplay;
    int width;

    live->area = (struct display_area){ 0, 0, screen_width, screen_height };
    if (options->vhs != VHS_OFF) {
        narrow_area(&live->area);
    }
    width = live->area.width / (live->window ? 1 : live->count) & ~1;
    if (window->x + window->width > screen_width
        || window->y + window->height > screen_height) {
        fprintf(stderr, "The window is not inside the screen of %dx%d\n",
                screen_width, screen_height);
        return -1;
    }
    for (int i = 0; i < live->count; i++) {
        struct view *view = &live->views[i];

        view->screen = (struct display_area){
            live->area.x + i * width, 0, width, screen_height,
        };
        if (live->window && i > 0) {
            view->screen = place_window(live, window);
        }
        processing_place(view->camera, &view->screen, options->fit,
                         &view->processing);
    }
    return 0;
}

static int open_mosaic(struct live *live)
{
    const struct display_area all = {
        0, 0, live->display.mode.hdisplay, live->display.mode.vdisplay,
    };

    live->mosaic = mosaic_open(all.width, all.height);
    if (live->mosaic == NULL) {
        return -1;
    }
    for (int i = 0; i < live->count; i++) {
        const struct processing *processing = &live->views[i].processing;

        if (mosaic_add(live->mosaic, processing->isp, &processing->source,
                       &processing->target, live->window && i > 0) < 0) {
            return -1;
        }
    }
    if (mosaic_start(live->mosaic) < 0) {
        return -1;
    }
    return share_with_display(live, all.width, all.height, &all, &all);
}

/* Take the screen and connect the devices */
static int open_output(struct live *live, const struct options *options)
{
    const struct view *first = &live->views[0];
    struct display_area corner = {
        PANEL_MARGIN, PANEL_MARGIN, PANEL_WIDTH, PANEL_HEIGHT,
    };

    if (display_open(&live->display) < 0
        || place_views(live, options) < 0) {
        return -1;
    }
    if (live->isp
        && (live->composed
                ? open_mosaic(live)
                : share_with_display(live, first->camera->width,
                                     first->camera->height,
                                     &first->processing.source,
                                     &first->processing.target)) < 0) {
        return -1;
    }
    /* One plane for all panels, transparent between them */
    corner.width += live->views[live->panels - 1].screen.x;
    return options->statistics ? display_open_panel(&live->display, &corner)
                               : 0;
}

static void print_places(const struct live *live)
{
    for (int i = 0; i < live->count; i++) {
        const struct view *view = &live->views[i];
        const struct processing *processing = &view->processing;

        printf("Frame %dx%d, display %s: %dx%d shown as %dx%d\n",
               view->camera->width, view->camera->height,
               live->display.mode.name, processing->source.width,
               processing->source.height, processing->target.width,
               processing->target.height);
    }
    fflush(stdout);
}

static int start(struct live *live, const struct options *options)
{
    for (int i = 0; i < live->count; i++) {
        if (open_view(&live->views[i], options) < 0) {
            return -1;
        }
    }
    if (open_output(live, options) < 0) {
        return -1;
    }
    if (options->verbose) {
        print_places(live);
    }
    for (int i = 0; i < live->count; i++) {
        if (camera_start(live->views[i].camera) < 0) {
            return -1;
        }
    }
    return 0;
}

int live_run(struct camera *cameras, int count, const struct options *options,
             const volatile sig_atomic_t *stopping)
{
    static struct live live;
    int result = -1;

    live.count = count;
    live.isp = options->isp;
    live.window = options->window.width > 0;
    live.composed = count > 1 || options->vhs != VHS_OFF;
    /* In a window there is no room for one */
    live.panels = live.window ? 1 : count;
    live.display.fd = -1;
    for (int i = 0; i < count; i++) {
        live.views[i].camera = &cameras[i];
        live.views[i].viewer.camera = &cameras[i];
    }
    if (vhs_open(&live.vhs, options->vhs, options->statistics) == 0
        && start(&live, options) == 0) {
        result = run(&live, options->verbose, stopping);
    }
    vhs_close(&live.vhs);
    /* The users of the memory before its owners */
    display_close(&live.display);
    mosaic_close(live.mosaic);
    for (int i = 0; i < count; i++) {
        camera_close(&cameras[i]);
        isp_close(live.views[i].processing.isp);
    }
    return result;
}
