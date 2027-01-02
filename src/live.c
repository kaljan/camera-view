/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    live.c
 * @brief   Live picture of one camera or two on the display
 *
 * One camera: a frame goes to the display as soon as it is converted. The
 * display cuts the picture, and scales it if the conversion allows that.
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

#include "area.h"
#include "buffer.h"
#include "converter.h"
#include "display.h"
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
    struct area screen;
    struct area source;             /* the part of the picture to show */
    struct area target;             /* its place on the screen */
    struct statistics statistics;
    struct statistics reported;
    struct viewer viewer;
    struct panel panel;
    double last_frame;
    /* Only with two cameras */
    bool fresh;                     /* not on the display yet */
    bool overdue;                   /* another one was lost by waiting */
};

struct live {
    struct display display;
    const struct converter_ops *ops;
    struct mosaic *mosaic;          /* NULL: directly from the converter */
    struct area area;               /* of the screen, for all views */
    struct vhs vhs;
    struct view views[LIVE_CAMERAS];
    int count;
    int panels;                     /* of the first views */
    bool window;                    /* the second view is above the first */
    bool composed;
    bool isp;                       /* it has times of its own */
    double start;
};

static double now(void)
{
    struct timespec time;

    clock_gettime(CLOCK_MONOTONIC, &time);
    return (double)time.tv_sec + (double)time.tv_nsec / 1e9;
}

/* true: the panel has changed */
static bool draw_panel(struct view *view, bool with_isp)
{
    struct processing *processing = &view->processing;
    struct viewer *viewer = &view->viewer;
    const struct settings settings = {
        &processing->taken, &processing->focus, &processing->sharpness,
    };

    if (view->statistics.seconds - viewer->last.seconds >= PANEL_SECONDS) {
        statistics_draw(&view->panel, &view->statistics, viewer, &settings,
                        with_isp);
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
        changed |= draw_panel(&live->views[i], live->isp);
    }
    for (int i = 0; changed && i < live->panels; i++) {
        panel_copy(&live->views[i].panel,
                   (uint32_t *)buffer->pixels + live->views[i].screen.x,
                   buffer->stride);
    }
    live->display.panel_drawn |= changed;
}

static void report(struct view *view, bool with_name, bool with_isp)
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
    statistics_print(total, last, with_isp);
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

static int convert(struct view *view, unsigned int index,
                   const uint16_t *frame, unsigned int picture)
{
    struct converter_result result;

    if (processing_adjust(view->camera, &view->processing, index, frame) < 0
        || processing_convert(&view->processing, index, picture,
                              &result) < 0) {
        return -1;
    }
    view->statistics.isp_seconds += result.process_us / 1e6;
    view->statistics.balance_seconds += result.balance_us / 1e6;
    return 0;
}

/* Convert the frame of the only camera and show it */
static int show(struct live *live, struct view *view, unsigned int index,
                const uint16_t *frame)
{
    if (convert(view, index, frame, (unsigned int)live->display.back) < 0) {
        return -1;
    }
    view->statistics.shown++;
    return display_flip(&live->display);
}

/* A frame for the common picture */
static int take(struct view *view, unsigned int index, const uint16_t *frame)
{
    if (view->fresh) {
        view->statistics.dropped++;
        view->overdue = true;
    }
    view->fresh = true;
    return convert(view, index, frame, 0);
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
                       : take(view, index, frame);
        view->statistics.convert_seconds += now() - start;
    }
    if (camera_release(view->camera, index) < 0) {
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
static int clean_bars(const struct live *live, const struct buffer *buffer)
{
    if (buffer_begin_cpu(buffer) < 0) {
        return -1;
    }
    for (int i = 0; i < (live->window ? 1 : live->count); i++) {
        const struct area *all = &live->views[i].screen;
        const struct area *used = &live->views[i].target;
        int right = used->x + used->width;
        int bottom = used->y + used->height;

        buffer_paint_black(buffer, all->x, all->y, all->width,
                           used->y - all->y);
        buffer_paint_black(buffer, all->x, bottom, all->width,
                           all->y + all->height - bottom);
        buffer_paint_black(buffer, all->x, used->y, used->x - all->x,
                           used->height);
        buffer_paint_black(buffer, right, used->y,
                           all->x + all->width - right, used->height);
    }
    return buffer_end_cpu(buffer);
}

static int play_tape(struct live *live, const struct buffer *buffer)
{
    const struct area *area = &live->area;
    uint8_t *pixels = buffer->data;
    const struct vhs_picture picture = {
        .luma = pixels + (size_t)area->y * buffer->stride + area->x,
        .chroma = pixels + buffer->uv_offset
                  + (size_t)area->y / 2 * buffer->stride + area->x,
        .stride = buffer->stride,
        .width = area->width,
        .height = area->height,
    };

    if (buffer_begin_cpu(buffer) < 0) {
        return -1;
    }
    vhs_play(&live->vhs, &picture);
    return buffer_end_cpu(buffer);
}

/* Put the last frames together, if it is time */
static int compose(struct live *live)
{
    struct display *display = &live->display;
    unsigned int back = (unsigned int)display->back;
    bool tape = live->vhs.standard != VHS_OFF;
    const struct buffer *buffer = &live->mosaic->pictures[back];
    double start;
    double seconds;

    if (!must_compose(live)) {
        return 0;
    }
    if (display->panel_plane != 0) {
        update_panels(live);
    }
    start = now();
    if ((tape && clean_bars(live, buffer) < 0)
        || mosaic_compose(live->mosaic, back) < 0
        || (tape && play_tape(live, buffer) < 0)) {
        return -1;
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
            report(&live->views[i], live->count > 1, live->isp);
        }
    }
    return 0;
}

static int open_view(struct live *live, struct view *view,
                     const struct options *options)
{
    const struct processing_settings settings = options_processing(options);

    return processing_prepare(view->camera, &view->processing, &settings) < 0
           || processing_open(view->camera, &view->processing, live->ops,
                              options->settings) < 0 ? -1 : 0;
}

/* The screen of an old television in the middle, it has 4:3 */
static void narrow_area(struct area *area)
{
    int width = area->height * 4 / 3 & ~1;

    if (width < area->width) {
        area->x = (area->width - width) / 2 & ~1;
        area->width = width;
    }
}

/* The window has the same distances to the sides of a narrower area */
static struct area place_window(const struct live *live,
                                        const struct area *window)
{
    const struct area *area = &live->area;
    int room = live->display.mode.hdisplay - window->width;
    struct area place = *window;

    if (place.width > area->width) {
        place.width = area->width;
    }
    place.x = room == 0 ? 0 : window->x * (area->width - place.width) / room;
    place.x = area->x + (place.x & ~1);
    return place;
}

static int place_views(struct live *live, const struct options *options)
{
    const struct area *window = &options->window;
    int screen_width = live->display.mode.hdisplay;
    int screen_height = live->display.mode.vdisplay;
    int width;

    live->area = (struct area){ 0, 0, screen_width, screen_height };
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
        struct converter *converter = view->processing.converter;

        view->screen = (struct area){
            live->area.x + i * width, 0, width, screen_height,
        };
        if (live->window && i > 0) {
            view->screen = place_window(live, window);
        }
        area_place(converter->width, converter->height, live->ops->scalable,
                   options->fit, &view->screen, &view->source, &view->target);
        converter_limit(converter, &view->source);
    }
    return 0;
}

static int open_mosaic(struct live *live)
{
    const struct area all = {
        0, 0, live->display.mode.hdisplay, live->display.mode.vdisplay,
    };

    _Static_assert(LIVE_CAMERAS == MOSAIC_TILES, "one for each");
    live->mosaic = mosaic_open(live->ops, all.width, all.height);
    if (live->mosaic == NULL) {
        return -1;
    }
    for (int i = 0; i < live->count; i++) {
        const struct view *view = &live->views[i];

        if (mosaic_add(live->mosaic, view->processing.converter,
                       &view->source, &view->target,
                       live->window && i > 0) < 0) {
            return -1;
        }
    }
    if (mosaic_start(live->mosaic) < 0) {
        return -1;
    }
    return display_open_video(&live->display, live->mosaic->format, all.width,
                              all.height, live->mosaic->pictures, &all, &all);
}

/* The display reads from the memory of the converter */
static int open_single(struct live *live)
{
    const struct view *view = &live->views[0];
    const struct converter *converter = view->processing.converter;

    _Static_assert(DISPLAY_BUFFERS == CONVERTER_PICTURES, "one for each");
    return display_open_video(&live->display, converter->format,
                              converter->width, converter->height,
                              converter->pictures, &view->source,
                              &view->target);
}

/* Take the screen and connect the devices */
static int open_output(struct live *live, const struct options *options)
{
    struct area corner = {
        PANEL_MARGIN, PANEL_MARGIN, PANEL_WIDTH, PANEL_HEIGHT,
    };

    if (display_open(&live->display) < 0
        || place_views(live, options) < 0) {
        return -1;
    }
    if ((live->composed ? open_mosaic(live) : open_single(live)) < 0) {
        return -1;
    }
    /* One plane for all panels, transparent between them */
    corner.width += live->views[live->panels - 1].screen.x;
    return options->statistics ? display_open_panel(&live->display, &corner)
                               : 0;
}

/* The part of the frame, also if its picture is smaller */
static void print_places(const struct live *live)
{
    for (int i = 0; i < live->count; i++) {
        const struct view *view = &live->views[i];
        const struct camera *camera = view->camera;
        const struct converter *converter = view->processing.converter;

        printf("Frame %dx%d, display %s: %dx%d shown as %dx%d\n",
               camera->width, camera->height, live->display.mode.name,
               view->source.width * camera->width / converter->width,
               view->source.height * camera->height / converter->height,
               view->target.width, view->target.height);
    }
    fflush(stdout);
}

static int start(struct live *live, const struct options *options)
{
    for (int i = 0; i < live->count; i++) {
        if (open_view(live, &live->views[i], options) < 0) {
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
    live.ops = options_converter(options);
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
    if (live.ops != NULL
        && vhs_open(&live.vhs, options->vhs, options->statistics) == 0
        && start(&live, options) == 0) {
        result = run(&live, options->verbose, stopping);
    }
    vhs_close(&live.vhs);
    /* The users of the memory before its owners */
    display_close(&live.display);
    mosaic_close(live.mosaic);
    for (int i = 0; i < count; i++) {
        camera_close(&cameras[i]);
        converter_close(live.views[i].processing.converter);
    }
    return result;
}
