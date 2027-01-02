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

#include <rawcam.h>

#include "area.h"
#include "display.h"
#include "layout.h"
#include "message.h"
#include "panel.h"
#include "statistics.h"
#include "timing.h"
#include "vhs.h"

#define REPORT_SECONDS      5.0
#define PANEL_SECONDS       1.0
#define PANEL_MARGIN        16      /* to the corner of the screen */

/* A camera and its part of the screen */
struct view {
    rawcam_t *camera;
    struct rawcam_state state;
    struct rawcam_area source;      /* the part of the picture to show */
    struct rawcam_area target;      /* its place on the screen */
    struct statistics statistics;
    struct statistics reported;
    struct viewer viewer;
    struct panel panel;
    /* Only for the common picture */
    const struct rawcam_picture *picture;   /* the last one, or NULL */
    bool fresh;                     /* not on the display yet */
    bool overdue;                   /* another one was lost by waiting */
};

struct live {
    struct display display;
    rawcam_mosaic_t *mosaic;        /* NULL: directly from the camera */
    struct layout layout;
    struct vhs vhs;
    struct view views[LIVE_CAMERAS];
    int count;
    int panels;                     /* of the first views */
    bool composed;
    bool isp;                       /* it has times of its own */
    double start;
};

/* true: the panel has changed */
static bool draw_panel(struct view *view, bool with_isp)
{
    struct viewer *viewer = &view->viewer;

    if (view->statistics.seconds - viewer->last.seconds >= PANEL_SECONDS) {
        statistics_draw(&view->panel, &view->statistics, viewer, &view->state,
                        with_isp);
    } else if (view->state.sharpness != viewer->sharpness
               && viewer->last.shown > 0) {
        statistics_draw_focus(&view->panel, viewer, &view->state);
    } else {
        return false;
    }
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
                   (uint32_t *)buffer->pixels + live->layout.views[i].x,
                   buffer->stride);
    }
    live->display.panel_drawn |= changed;
}

static void report(struct view *view, bool with_name, bool with_isp)
{
    const struct statistics *total = &view->statistics;
    struct statistics *last = &view->reported;
    const struct rawcam_state *state = &view->state;

    if (total->seconds - last->seconds < REPORT_SECONDS) {
        return;
    }
    if (with_name) {
        printf("CSI%d: ", rawcam_get_info(view->camera)->connector);
    }
    statistics_print(total, last, with_isp);
    if (state->exposure_automatic) {
        printf("exposure %.0f us, gain %.2f\n", state->exposure, state->gain);
    }
    if (state->focus_automatic) {
        printf("focus %d%s\n", state->focus,
               state->focus_ready ? "" : ", searching");
    }
    fflush(stdout);
}

/* Show the picture of the only camera */
static int show(struct live *live, struct view *view,
                const struct rawcam_picture *picture)
{
    double start;
    int result;

    if (live->display.panel_plane != 0) {
        update_panels(live);
    }
    start = timing_now();
    result = display_flip(&live->display, picture);
    rawcam_unref(picture);
    view->statistics.convert_seconds += timing_now() - start;
    view->statistics.shown++;
    return result;
}

/* Keep it for the common picture */
static void keep(struct view *view, const struct rawcam_picture *picture)
{
    if (view->fresh) {
        view->statistics.dropped++;
        view->overdue = true;
    }
    view->fresh = true;
    rawcam_unref(view->picture);
    view->picture = picture;
}

/* Take the frame that is ready, if any */
static int handle_camera(struct live *live, struct view *view)
{
    bool alone = live->mosaic == NULL;
    bool skip = alone && live->display.flip_pending;
    const struct rawcam_picture *picture = NULL;
    double now = timing_now();
    int result = skip ? rawcam_skip(view->camera)
                      : rawcam_get(view->camera, &picture);

    if (result <= 0) {
        return result;
    }
    view->statistics.seconds = now - live->start;
    if (skip) {
        view->statistics.dropped++;
        return 0;
    }
    rawcam_get_state(view->camera, &view->state);
    view->statistics.convert_seconds += view->state.frame_ms / 1e3;
    view->statistics.isp_seconds += view->state.process_ms / 1e3;
    view->statistics.balance_seconds += view->state.balance_ms / 1e3;
    if (alone) {
        return show(live, view, picture);
    }
    keep(view, picture);
    return 0;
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

static void paint_black(const struct rawcam_picture *picture,
                        const struct rawcam_area *area)
{
    uint8_t *luma = (uint8_t *)picture->data + area->x;
    uint8_t *chroma = luma + picture->uv_offset;

    for (int y = area->y; y < area->y + area->height; y++) {
        memset(luma + (size_t)y * picture->stride, 0, (size_t)area->width);
        if (y % 2 == 0) {
            memset(chroma + (size_t)y / 2 * picture->stride, 128,
                   (size_t)area->width);
        }
    }
}

/*
 * The bars beside the pictures: the scaler does not write there, so they would
 * be played from the tape again and again. The window may cover a part of them.
 */
static void clean_bars(const struct live *live,
                       const struct rawcam_picture *picture)
{
    const struct layout *layout = &live->layout;

    for (int i = 0; i < (layout->window ? 1 : layout->count); i++) {
        struct rawcam_area bars[LAYOUT_BARS];

        layout_bars(&layout->views[i], &live->views[i].target, bars);
        for (int j = 0; j < LAYOUT_BARS; j++) {
            struct rawcam_area parts[LAYOUT_BARS];
            struct rawcam_area covered = { bars[j].x, bars[j].y, 0, 0 };

            if (layout->window) {
                covered = area_common(&bars[j], &live->views[1].target);
            }
            if (covered.width == 0 || covered.height == 0) {
                paint_black(picture, &bars[j]);
                continue;
            }
            layout_bars(&bars[j], &covered, parts);
            for (int k = 0; k < LAYOUT_BARS; k++) {
                paint_black(picture, &parts[k]);
            }
        }
    }
}

static int play_tape(struct live *live, const struct rawcam_picture *picture)
{
    const struct rawcam_area *area = &live->layout.all;
    uint8_t *pixels = picture->data;
    const struct vhs_picture played = {
        .luma = pixels + (size_t)area->y * picture->stride + area->x,
        .chroma = pixels + picture->uv_offset
                  + (size_t)area->y / 2 * picture->stride + area->x,
        .stride = picture->stride,
        .width = area->width,
        .height = area->height,
    };

    if (rawcam_begin_cpu(picture) < 0) {
        return -1;
    }
    clean_bars(live, picture);
    vhs_play(&live->vhs, &played);
    return rawcam_end_cpu(picture);
}

/* Put the last frames together, if it is time */
static int compose(struct live *live)
{
    const struct rawcam_picture *picture;
    double start;
    double seconds;
    int result;

    if (!must_compose(live)) {
        return 0;
    }
    if (live->display.panel_plane != 0) {
        update_panels(live);
    }
    start = timing_now();
    result = rawcam_mosaic_compose(live->mosaic, &picture);
    if (result <= 0) {
        return result;
    }
    if (live->vhs.standard != VHS_OFF && play_tape(live, picture) < 0) {
        return -1;
    }
    /* It is the work for both, and counts for those with a new frame */
    seconds = timing_now() - start;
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
    result = display_flip(&live->display, picture);
    rawcam_unref(picture);
    return result;
}

static int run(struct live *live, bool verbose,
               const volatile sig_atomic_t *stopping)
{
    live->start = timing_now();
    for (int i = 0; i < live->count; i++) {
        board_load(&live->views[i].viewer.load);
    }

    while (!*stopping) {
        struct pollfd events[1 + LIVE_CAMERAS] = {
            { .fd = live->display.fd, .events = POLLIN },
        };

        for (int i = 0; i < live->count; i++) {
            events[1 + i] = (struct pollfd){
                .fd = rawcam_fd(live->views[i].camera), .events = POLLIN,
            };
        }
        if (poll(events, (nfds_t)(1 + live->count), LIVE_TIMEOUT_MS) < 0) {
            if (errno == EINTR) {
                continue;
            }
            message_errno("poll");
            return -1;
        }
        /* First the display: it frees the buffer for the frame */
        if (events[0].revents != 0
            && display_handle_events(&live->display) < 0) {
            return -1;
        }
        for (int i = 0; i < live->count; i++) {
            if (handle_camera(live, &live->views[i]) < 0) {
                return -1;
            }
        }
        if (live->mosaic != NULL && compose(live) < 0) {
            return -1;
        }
        for (int i = 0; verbose && i < live->count; i++) {
            report(&live->views[i], live->count > 1, live->isp);
        }
    }
    return 0;
}

static int place_views(struct live *live, const struct options *options)
{
    const struct layout_settings settings = {
        .width = live->display.mode.hdisplay,
        .height = live->display.mode.vdisplay,
        .count = live->count,
        .window = options->window,
        .narrow = options->vhs != VHS_OFF,
    };

    _Static_assert(LIVE_CAMERAS == LAYOUT_VIEWS, "one for each");
    if (layout_make(&live->layout, &settings) < 0) {
        return -1;
    }
    for (int i = 0; i < live->count; i++) {
        struct view *view = &live->views[i];
        const struct rawcam_picture *picture = rawcam_picture(view->camera, 0);

        area_place(picture->width, picture->height, live->isp,
                   options->fit, &live->layout.views[i], &view->source,
                   &view->target);
        rawcam_limit(view->camera, &view->source);
    }
    return 0;
}

static int open_mosaic(struct live *live, const char *converter)
{
    const struct rawcam_area all = {
        0, 0, live->display.mode.hdisplay, live->display.mode.vdisplay,
    };
    const struct rawcam_picture *pictures[DISPLAY_PICTURES];
    int count;

    _Static_assert(LIVE_CAMERAS == RAWCAM_MOSAIC_CAMERAS, "one for each");
    live->mosaic = rawcam_mosaic_open(converter, all.width, all.height);
    if (live->mosaic == NULL) {
        return -1;
    }
    for (int i = 0; i < live->count; i++) {
        const struct view *view = &live->views[i];

        if (rawcam_mosaic_add(live->mosaic, view->camera, &view->source,
                              &view->target,
                              live->layout.window && i > 0) < 0) {
            return -1;
        }
    }
    if (rawcam_mosaic_start(live->mosaic) < 0) {
        return -1;
    }
    count = rawcam_mosaic_picture_count(live->mosaic);
    for (int i = 0; i < count && i < DISPLAY_PICTURES; i++) {
        pictures[i] = rawcam_mosaic_picture(live->mosaic, (unsigned int)i);
    }
    return display_open_video(&live->display, pictures, count, &all, &all);
}

/* The display reads from the memory of the camera pictures */
static int open_single(struct live *live)
{
    const struct view *view = &live->views[0];
    const struct rawcam_picture *pictures[DISPLAY_PICTURES];
    int count = rawcam_picture_count(view->camera);

    for (int i = 0; i < count && i < DISPLAY_PICTURES; i++) {
        pictures[i] = rawcam_picture(view->camera, (unsigned int)i);
    }
    return display_open_video(&live->display, pictures, count, &view->source,
                              &view->target);
}

/* Take the screen and connect the devices */
static int open_output(struct live *live, const struct options *options)
{
    struct rawcam_area corner = {
        PANEL_MARGIN, PANEL_MARGIN, PANEL_WIDTH, PANEL_HEIGHT,
    };

    if (display_open(&live->display) < 0
        || place_views(live, options) < 0) {
        return -1;
    }
    if ((live->composed ? open_mosaic(live, options->camera.converter)
                        : open_single(live)) < 0) {
        return -1;
    }
    /* One plane for all panels, transparent between them */
    corner.width += live->layout.views[live->panels - 1].x;
    return options->statistics ? display_open_panel(&live->display, &corner)
                               : 0;
}

/* The part of the frame, also if its picture is smaller */
static void print_places(const struct live *live)
{
    for (int i = 0; i < live->count; i++) {
        const struct view *view = &live->views[i];
        const struct rawcam_info *camera = rawcam_get_info(view->camera);
        const struct rawcam_picture *picture = rawcam_picture(view->camera, 0);

        printf("Frame %dx%d, display %s: %dx%d shown as %dx%d\n",
               camera->width, camera->height, live->display.mode.name,
               view->source.width * camera->width / picture->width,
               view->source.height * camera->height / picture->height,
               view->target.width, view->target.height);
    }
    fflush(stdout);
}

static int start(struct live *live, const struct options *options)
{
    if (open_output(live, options) < 0) {
        return -1;
    }
    if (options->verbose) {
        print_places(live);
    }
    for (int i = 0; i < live->count; i++) {
        if (rawcam_start(live->views[i].camera) < 0) {
            return -1;
        }
    }
    return 0;
}

int live_run(rawcam_t *const *cameras, int count,
             const struct options *options,
             const volatile sig_atomic_t *stopping)
{
    static struct live live;
    int result = -1;

    live.count = count;
    live.isp = options->isp;
    live.composed = count > 1 || options->vhs != VHS_OFF;
    /* In a window there is no room for one */
    live.panels = options->window.width > 0 ? 1 : count;
    live.display.fd = -1;
    for (int i = 0; i < count; i++) {
        live.views[i].camera = cameras[i];
        live.views[i].viewer.camera = rawcam_get_info(cameras[i]);
    }
    if (vhs_open(&live.vhs, options->vhs, options->statistics) == 0
        && start(&live, options) == 0) {
        result = run(&live, options->verbose, stopping);
    }
    vhs_close(&live.vhs);
    /* The users of the memory before its owners */
    display_close(&live.display);
    rawcam_mosaic_close(live.mosaic);
    for (int i = 0; i < count; i++) {
        rawcam_unref(live.views[i].picture);
    }
    return result;
}
