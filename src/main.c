/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    main.c
 * @brief   Live picture of the IMX219 camera on the HDMI display
 *
 * The picture fills the screen; what does not fit is cut off equally on both
 * sides. It is never enlarged: a smaller one is in the middle. The hardware ISP
 * converts the 1640x1232 raw frames at the full size and the display controller
 * scales them, or the CPU converts them to 820x616, which is not scaled.
 * SIGINT and SIGTERM stop the program, and the console returns.
 *
 * Without the display, the program saves a raw frame of the camera to a file
 * or converts such a file on the ISP.
 */
#define _DEFAULT_SOURCE

#include <errno.h>
#include <getopt.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "camera.h"
#include "convert.h"
#include "display.h"
#include "exposure.h"
#include "frame.h"
#include "isp.h"
#include "panel.h"
#include "statistics.h"

#define PROGRAM             "camera-view"
/*
 * The whole sensor with 2x2 binning. The 1920x1080 mode of the driver bins only
 * the lines, which makes the picture half as high as it should be.
 */
#define CAMERA_WIDTH        1640
#define CAMERA_HEIGHT       1232
#define FRAME_TIMEOUT_MS    2000
#define ADJUST_FRAMES       5       /* frames between steps of the automatics */
#define SETTLE_FRAMES       150     /* a saved frame waits for them at most */
#define DEFAULT_EXPOSURE    30000.0 /* microseconds */
#define DEFAULT_GAIN        4.57
#define MAX_GAIN            10.67   /* of the IMX219 */
#define DEFAULT_PASSES      10
#define REPORT_SECONDS      5.0
#define PANEL_SECONDS       1.0
#define PANEL_MARGIN        16      /* to the corner of the screen */
#define ISP_SETTINGS        "/usr/share/ti-vision-apps/dcc/imx219/"

static struct isp_sensor imx219 = {
    .dcc_id = 219,
    .bits = 10,
    .viss_file = ISP_SETTINGS "dcc_viss_10b_1640x1232.bin",
    .aewb_file = ISP_SETTINGS "dcc_2a_10b_1640x1232.bin",
};

struct options {
    double exposure;    /* microseconds; -1: automatic, also for the gain */
    double gain;        /* factor */
    int brightness;     /* percent, for the automatic exposure */
    int passes;         /* of the frame to convert */
    const char *save;   /* file for a raw frame, or NULL */
    const char *input;  /* files to convert, or NULL */
    const char *output;
    bool isp;
    bool fit;           /* the whole frame, not the whole screen */
    bool statistics;    /* on the picture */
    bool turned;
    bool verbose;
};

/* What changes the picture from frame to frame */
struct processing {
    struct converter converter;
    struct isp *isp;                /* NULL: the converter is used */
    struct isp_exposure taken;      /* exposure of the frames, for the ISP */
    struct display_area source;     /* the part of the frame to show */
    struct display_area target;     /* its place on the screen */
    double line_seconds;
    struct exposure exposure;
    bool automatic;
    unsigned int frames;
};

static volatile sig_atomic_t stopping;

static void stop(int signal_number)
{
    (void)signal_number;
    stopping = 1;
}

static void usage(FILE *stream)
{
    fprintf(stream,
            "Usage: " PROGRAM " [options]\n"
            "       " PROGRAM " [options] --save-raw FILE\n"
            "       " PROGRAM " [options] --convert INPUT OUTPUT\n"
            "Live picture of the IMX219 camera on the HDMI display, or one "
            "frame in a file.\n"
            "\n"
            "  -c, --conversion HOW  cpu: on the processor (default), isp: "
            "in hardware\n"
            "  -f, --fit             show the whole frame with black bars, "
            "instead of\n"
            "                        filling the screen; only with -c isp\n"
            "  -b, --brightness N    brightness of the picture, 5-95 "
            "(default: 45)\n"
            "  -e, --exposure US     fixed exposure in microseconds\n"
            "  -g, --gain FACTOR     fixed analogue gain, 1.0-10.67\n"
            "  -r, --rotate          turn the picture by 180 degrees\n"
            "  -s, --save-raw FILE   save a raw frame of the camera\n"
            "  -x, --convert         convert the raw frame INPUT to the NV12 "
            "picture\n"
            "                        OUTPUT in the ISP; -e, -g and -r tell how "
            "it was\n"
            "                        taken (default: 30000 us, 1.0)\n"
            "  -t, --stats           statistics on the picture\n"
            "  -n, --passes N        passes of --convert through the ISP "
            "(default: 10)\n"
            "  -v, --verbose         frame rate and exposure every 5 "
            "seconds\n"
            "  -h, --help            this help\n"
            "\n"
            "Exposure and gain are automatic unless one of them is given.\n");
}

static int number(const char *text, int min, int max, int *result)
{
    char *end;
    long value;

    errno = 0;
    value = strtol(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0' || value < min
        || value > max) {
        return -1;
    }
    *result = (int)value;
    return 0;
}

static int real_number(const char *text, double min, double max,
                       double *result)
{
    char *end;
    double value;

    errno = 0;
    value = strtod(text, &end);
    if (errno != 0 || end == text || *end != '\0'
        || !(value >= min && value <= max)) {
        return -1;
    }
    *result = value;
    return 0;
}

/* The files of --convert, nothing otherwise */
static int parse_files(int count, char **files, bool convert,
                       struct options *options)
{
    if (count != (convert ? 2 : 0) || (convert && options->save != NULL)) {
        usage(stderr);
        return -1;
    }
    if (convert) {
        options->input = files[0];
        options->output = files[1];
    }
    return 0;
}

/* 0: go on, 1: help was shown, -1: wrong arguments */
static int parse_options(int argc, char **argv, struct options *options)
{
    static const struct option names[] = {
        { "conversion", required_argument, NULL, 'c' },
        { "fit", no_argument, NULL, 'f' },
        { "brightness", required_argument, NULL, 'b' },
        { "exposure", required_argument, NULL, 'e' },
        { "gain", required_argument, NULL, 'g' },
        { "rotate", no_argument, NULL, 'r' },
        { "save-raw", required_argument, NULL, 's' },
        { "convert", no_argument, NULL, 'x' },
        { "stats", no_argument, NULL, 't' },
        { "passes", required_argument, NULL, 'n' },
        { "verbose", no_argument, NULL, 'v' },
        { "help", no_argument, NULL, 'h' },
        { NULL, 0, NULL, 0 },
    };
    bool convert = false;
    int option;

    while ((option = getopt_long(argc, argv, "c:fb:e:g:rs:xtn:vh", names,
                                 NULL)) != -1) {
        switch (option) {
        case 'c':
            options->isp = strcmp(optarg, "isp") == 0;
            if (!options->isp && strcmp(optarg, "cpu") != 0) {
                fprintf(stderr, "Wrong conversion '%s'\n", optarg);
                return -1;
            }
            break;
        case 'f':
            options->fit = true;
            break;
        case 'b':
            if (number(optarg, 5, 95, &options->brightness) < 0) {
                fprintf(stderr, "Wrong brightness '%s'\n", optarg);
                return -1;
            }
            break;
        case 'e':
            if (real_number(optarg, 1.0, 1e6, &options->exposure) < 0) {
                fprintf(stderr, "Wrong exposure '%s'\n", optarg);
                return -1;
            }
            break;
        case 'g':
            if (real_number(optarg, 1.0, MAX_GAIN, &options->gain) < 0) {
                fprintf(stderr, "Wrong gain '%s'\n", optarg);
                return -1;
            }
            break;
        case 'r':
            options->turned = true;
            break;
        case 's':
            options->save = optarg;
            break;
        case 'x':
            convert = true;
            break;
        case 't':
            options->statistics = true;
            break;
        case 'n':
            if (number(optarg, 1, 1000000, &options->passes) < 0) {
                fprintf(stderr, "Wrong number of passes '%s'\n", optarg);
                return -1;
            }
            break;
        case 'v':
            options->verbose = true;
            break;
        case 'h':
            usage(stdout);
            return 1;
        default:
            usage(stderr);
            return -1;
        }
    }
    if (options->fit && !options->isp) {
        fprintf(stderr, "--fit needs --conversion isp\n");
        return -1;
    }
    return parse_files(argc - optind, argv + optind, convert, options);
}

static double now(void)
{
    struct timespec time;

    clock_gettime(CLOCK_MONOTONIC, &time);
    return (double)time.tv_sec + (double)time.tv_nsec / 1e9;
}

static int smaller(int a, int b)
{
    return a < b ? a : b;
}

/* The display shows it together with the next picture */
static void update_panel(struct display *display, struct viewer *viewer,
                         const struct statistics *total,
                         const struct processing *processing)
{
    static struct panel panel;
    struct display_buffer *buffer = display_panel(display);

    if (total->seconds - viewer->last.seconds < PANEL_SECONDS) {
        return;
    }
    statistics_draw(&panel, total, viewer, &processing->taken,
                    processing->isp != NULL);
    panel_copy(&panel, buffer->pixels, buffer->stride);
    display->panel_drawn = true;
}

static void report(const struct statistics *total, struct statistics *last,
                   const struct processing *processing)
{
    if (total->seconds - last->seconds < REPORT_SECONDS) {
        return;
    }
    statistics_print(total, last, processing->isp != NULL);
    if (processing->automatic) {
        printf("exposure %u us, gain %.2f\n", processing->taken.time_us,
               processing->taken.gain / 1024.0);
    }
    fflush(stdout);
}

/* One direction of the picture: a part of the frame, a part of the screen */
struct span {
    int source;
    int source_size;
    int target;
    int target_size;
};

/*
 * The middle of the frame in the middle of the screen. All numbers of the frame
 * are even: a cell of the sensor or of the colours of NV12 stays whole.
 */
static struct span place_span(int frame, int cell, int screen, double scale)
{
    int target = smaller((int)(frame / cell * scale + 0.5), screen) & ~1;
    int source = smaller((int)(target / scale + 0.5) * cell, frame) & ~1;

    return (struct span){
        .source = (frame - source) / 2 & ~1,
        .source_size = source,
        .target = (screen - target) / 2,
        .target_size = target,
    };
}

/*
 * Fill the screen or fit into it, but never enlarge. The CPU makes one pixel of
 * a cell of 2x2, and that picture cannot be scaled.
 */
static void place(const struct camera *camera, const struct display *display,
                  bool fit, struct processing *processing)
{
    int cell = processing->isp == NULL ? 2 : 1;
    double across = (double)display->mode.hdisplay * cell / camera->width;
    double down = (double)display->mode.vdisplay * cell / camera->height;
    double scale = (across < down) == fit ? across : down;
    struct span x;
    struct span y;

    if (processing->isp == NULL || scale > 1.0) {
        scale = 1.0;
    }
    x = place_span(camera->width, cell, display->mode.hdisplay, scale);
    y = place_span(camera->height, cell, display->mode.vdisplay, scale);
    processing->source = (struct display_area){
        x.source, y.source, x.source_size, y.source_size,
    };
    processing->target = (struct display_area){
        x.target, y.target, x.target_size, y.target_size,
    };
}

/* Convert a frame into the back buffer on the CPU */
static void convert(const struct camera *camera, struct display *display,
                    const struct processing *processing, const uint16_t *frame)
{
    struct display_buffer *buffer = display_back(display);
    const struct display_area *source = &processing->source;
    const struct display_area *target = &processing->target;

    convert_frame(&processing->converter,
                  frame + (size_t)source->y * camera->stride / sizeof(*frame)
                      + source->x,
                  camera->stride,
                  (uint32_t *)buffer->pixels
                      + (size_t)target->y * buffer->stride / sizeof(uint32_t)
                      + target->x,
                  buffer->stride, target->width, target->height);
}

/*
 * The same with the ISP: the whole frame, the display cuts and scales it. The
 * three devices work in the same memory, so the CPU does not touch the pixels.
 */
static int convert_isp(const struct display *display,
                       const struct processing *processing,
                       struct statistics *statistics, unsigned int index)
{
    struct isp_result result;

    if (isp_process(processing->isp, index, (unsigned int)display->back,
                    &processing->taken, &result) < 0) {
        return -1;
    }
    statistics->isp_seconds += result.process_us / 1e6;
    statistics->balance_seconds += result.aewb_us / 1e6;
    return 0;
}

static int show(const struct camera *camera, struct display *display,
                const struct processing *processing,
                struct statistics *statistics, unsigned int index,
                const uint16_t *frame)
{
    if (processing->isp == NULL) {
        convert(camera, display, processing, frame);
    } else if (convert_isp(display, processing, statistics, index) < 0) {
        return -1;
    }
    return display_flip(display);
}

static int apply_exposure(struct camera *camera,
                          struct processing *processing, int lines, int gain)
{
    if (camera_set_exposure(camera, lines) < 0
        || camera_set_gain(camera, gain) < 0) {
        return -1;
    }
    processing->taken.time_us =
        (unsigned int)(lines * processing->line_seconds * 1e6 + 0.5);
    processing->taken.gain =
        (unsigned int)(exposure_gain_factor(gain) * 1024.0f);
    return 0;
}

/* 1: the exposure is right for this frame, 0: it was changed */
static int follow_light(struct camera *camera, struct processing *processing,
                        const uint16_t *frame)
{
    float brightness = exposure_measure(frame, camera->stride, camera->width,
                                        camera->height);

    if (!exposure_update(&processing->exposure, brightness)) {
        return 1;
    }
    return apply_exposure(camera, processing, processing->exposure.lines,
                          processing->exposure.gain);
}

/* A new exposure is seen a few frames later */
static int adjust(struct camera *camera, struct processing *processing,
                  unsigned int index, const uint16_t *frame)
{
    int result;

    if (processing->frames++ % ADJUST_FRAMES != 0) {
        return 0;
    }
    if (processing->isp == NULL) {
        convert_balance(&processing->converter, frame, camera->stride,
                        camera->width, camera->height);
    }
    if (!processing->automatic) {
        return 0;
    }
    if (processing->isp != NULL
        && isp_begin_cpu(isp_raw_buffer(processing->isp, index)) < 0) {
        return -1;
    }
    result = follow_light(camera, processing, frame);
    if (processing->isp != NULL
        && isp_end_cpu(isp_raw_buffer(processing->isp, index)) < 0) {
        return -1;
    }
    return result < 0 ? -1 : 0;
}

/* Take the frame that is ready, if any */
static int handle_frame(struct camera *camera, struct display *display,
                        struct processing *processing,
                        struct statistics *statistics, struct viewer *viewer)
{
    const uint16_t *frame;
    unsigned int index;
    int result = camera_acquire(camera, &index, &frame);

    if (result <= 0) {
        return result;
    }
    result = 0;
    if (display->flip_pending) {
        statistics->dropped++;
    } else {
        double start;

        if (display->panel_plane != 0) {
            update_panel(display, viewer, statistics, processing);
        }
        start = now();
        result = adjust(camera, processing, index, frame);
        if (result == 0) {
            result = show(camera, display, processing, statistics, index,
                          frame);
        }
        statistics->convert_seconds += now() - start;
        statistics->shown++;
    }
    if (camera_release(camera, index) < 0) {
        return -1;
    }
    return result;
}

static int run(struct camera *camera, struct display *display,
               struct processing *processing, bool verbose)
{
    struct statistics statistics = { 0 };
    struct statistics reported = { 0 };
    struct viewer viewer = { 0 };
    double start = now();
    double last_frame = start;

    board_load(&viewer.load);

    while (!stopping) {
        struct pollfd events[] = {
            { .fd = camera->fd, .events = POLLIN },
            { .fd = display->fd, .events = POLLIN },
        };
        int ready = poll(events, 2, FRAME_TIMEOUT_MS);

        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("poll");
            return -1;
        }
        /* First the display: it frees the buffer for the frame */
        if (events[1].revents != 0 && display_handle_events(display) < 0) {
            return -1;
        }
        if (events[0].revents & (POLLERR | POLLHUP | POLLNVAL)) {
            fprintf(stderr, "The camera stopped\n");
            return -1;
        }
        if (events[0].revents & POLLIN) {
            last_frame = now();
            statistics.seconds = last_frame - start;
            if (handle_frame(camera, display, processing, &statistics,
                             &viewer) < 0) {
                return -1;
            }
        } else if (now() - last_frame > FRAME_TIMEOUT_MS / 1000.0) {
            fprintf(stderr, "No frames from the camera\n");
            return -1;
        }
        if (verbose) {
            report(&statistics, &reported, processing);
        }
    }
    return 0;
}

/* Set the first exposure: automatic, or as in the options */
static int prepare(struct camera *camera, struct processing *processing,
                   const struct options *options)
{
    int min_lines;
    int max_lines;

    convert_init(&processing->converter, camera->turned);
    if (camera_get_timing(camera, &min_lines, &max_lines,
                          &processing->line_seconds) < 0) {
        return -1;
    }
    processing->automatic = options->exposure < 0 && options->gain < 0;
    if (!processing->automatic) {
        double exposure = options->exposure < 0 ? DEFAULT_EXPOSURE
                                                : options->exposure;
        double gain = options->gain < 0 ? DEFAULT_GAIN : options->gain;
        int lines = (int)(exposure / 1e6 / processing->line_seconds + 0.5);

        if (lines < min_lines || lines > max_lines) {
            fprintf(stderr, "The exposure must be %.0f-%.0f us\n",
                    min_lines * processing->line_seconds * 1e6,
                    max_lines * processing->line_seconds * 1e6);
            return -1;
        }
        return apply_exposure(camera, processing, lines,
                              exposure_gain_code((float)gain));
    }
    exposure_init(&processing->exposure, (float)options->brightness / 100.0f,
                  min_lines, max_lines, processing->line_seconds);
    return apply_exposure(camera, processing, processing->exposure.lines,
                          processing->exposure.gain);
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

/* The display reads from the memory of the ISP */
static int share_with_display(const struct camera *camera,
                              struct display *display,
                              const struct processing *processing)
{
    struct display_picture pictures[DISPLAY_BUFFERS];

    _Static_assert(DISPLAY_BUFFERS == ISP_PICTURES, "one for each");
    for (unsigned int i = 0; i < DISPLAY_BUFFERS; i++) {
        const struct isp_buffer *buffer = isp_picture(processing->isp, i);

        pictures[i] = (struct display_picture){
            .fd = buffer->fd,
            .stride = buffer->stride,
            .uv_offset = buffer->uv_offset,
        };
    }
    return display_open_video(display, camera->width, camera->height,
                              pictures, &processing->source,
                              &processing->target);
}

/* Take the screen and connect the devices */
static int open_picture(struct camera *camera, struct display *display,
                        struct processing *processing,
                        const struct options *options)
{
    if (!options->isp) {
        if (camera_allocate(camera) < 0 || display_open(display) < 0) {
            return -1;
        }
        place(camera, display, false, processing);
        return 0;
    }
    imx219.blue_first = camera->turned;
    processing->isp = isp_open(&imx219, camera->width, camera->height);
    if (processing->isp == NULL
        || share_with_camera(camera, processing->isp) < 0
        || display_open(display) < 0) {
        return -1;
    }
    place(camera, display, options->fit, processing);
    if (share_with_display(camera, display, processing) < 0) {
        display_close(display);
        return -1;
    }
    return 0;
}

static int open_output(struct camera *camera, struct display *display,
                       struct processing *processing,
                       const struct options *options)
{
    const struct display_area corner = {
        PANEL_MARGIN, PANEL_MARGIN, PANEL_WIDTH, PANEL_HEIGHT,
    };

    if (open_picture(camera, display, processing, options) < 0) {
        return -1;
    }
    if (options->statistics && display_open_panel(display, &corner) < 0) {
        display_close(display);
        return -1;
    }
    return 0;
}

static int save_frame(const struct camera *camera,
                      const struct processing *processing, const char *path,
                      const uint16_t *frame)
{
    if (frame_save(path, frame, camera->stride, camera->width,
                   camera->height) < 0) {
        return -1;
    }
    printf("%s: %dx%d %s, 10 bits in 16; for --convert: %s-e %u -g %.2f\n",
           path, camera->width, camera->height,
           camera->turned ? "BGGR" : "RGGB", camera->turned ? "-r " : "",
           processing->taken.time_us, processing->taken.gain / 1024.0);
    return 0;
}

/* Wait until the exposure is right and save one frame */
static int save_raw(struct camera *camera, struct processing *processing,
                    const char *path)
{
    int frames = 0;

    if (camera_allocate(camera) < 0 || camera_start(camera) < 0) {
        return -1;
    }
    while (!stopping) {
        struct pollfd event = { .fd = camera->fd, .events = POLLIN };
        int ready = poll(&event, 1, FRAME_TIMEOUT_MS);
        const uint16_t *frame;
        unsigned int index;
        int result;

        if (ready < 0 && errno == EINTR) {
            continue;
        }
        if (ready <= 0 || !(event.revents & POLLIN)) {
            fprintf(stderr, "No frames from the camera\n");
            return -1;
        }
        result = camera_acquire(camera, &index, &frame);
        if (result < 0) {
            return -1;
        }
        if (result == 0) {
            continue;
        }
        if (++frames >= SETTLE_FRAMES) {
            return save_frame(camera, processing, path, frame);
        }
        if (frames % ADJUST_FRAMES == 0) {
            result = processing->automatic
                         ? follow_light(camera, processing, frame) : 1;
            if (result != 0) {
                return result < 0 ? -1 : save_frame(camera, processing, path,
                                                    frame);
            }
        }
        if (camera_release(camera, index) < 0) {
            return -1;
        }
    }
    return -1;
}

static int convert_file(const struct options *options)
{
    struct isp_exposure exposure = { .time_us = 30000, .gain = 1024 };

    if (options->exposure >= 0) {
        exposure.time_us = (unsigned int)(options->exposure + 0.5);
    }
    if (options->gain >= 0) {
        exposure.gain = (unsigned int)(options->gain * 1024.0 + 0.5);
    }
    imx219.blue_first = options->turned;
    return frame_convert(&imx219, CAMERA_WIDTH, CAMERA_HEIGHT, options->input,
                         options->output, &exposure, options->passes);
}

int main(int argc, char **argv)
{
    struct options options = {
        .exposure = -1, .gain = -1, .brightness = 45,
        .passes = DEFAULT_PASSES,
    };
    static struct processing processing;
    struct sigaction action = { .sa_handler = stop };
    struct camera camera;
    struct display display;
    int result;

    printf(PROGRAM " " VERSION "\n");
    fflush(stdout);
    result = parse_options(argc, argv, &options);
    if (result != 0) {
        return result < 0 ? 2 : 0;
    }
    if (options.input != NULL) {
        return convert_file(&options) < 0 ? 1 : 0;
    }
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);

    if (camera_open(&camera, CAMERA_WIDTH, CAMERA_HEIGHT,
                    options.turned) < 0) {
        return 1;
    }
    result = -1;
    if (options.save != NULL) {
        if (prepare(&camera, &processing, &options) == 0) {
            result = save_raw(&camera, &processing, options.save);
        }
    } else if (prepare(&camera, &processing, &options) == 0
               && open_output(&camera, &display, &processing,
                              &options) == 0) {
        if (options.verbose) {
            printf("Camera %dx%d, display %s: %dx%d shown as %dx%d\n",
                   camera.width, camera.height, display.mode.name,
                   processing.source.width, processing.source.height,
                   processing.target.width, processing.target.height);
            fflush(stdout);
        }
        if (camera_start(&camera) == 0) {
            result = run(&camera, &display, &processing, options.verbose);
        }
        display_close(&display);
    }
    camera_close(&camera);
    isp_close(processing.isp);
    return result < 0 ? 1 : 0;
}
