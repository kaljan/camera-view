/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    main.c
 * @brief   Live picture of the IMX219 camera on the HDMI display
 *
 * 1640x1232 raw frames are shown as 820x616 in the middle of the screen; what
 * does not fit is cut off equally on both sides. The CPU converts them at half
 * the size, or the hardware ISP at the full size and the display controller
 * scales them. SIGINT and SIGTERM stop the program, and the console returns.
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
#include "isp.h"

#define PROGRAM             "camera-view"
/*
 * The whole sensor with 2x2 binning. The 1920x1080 mode of the driver bins only
 * the lines, which makes the picture half as high as it should be.
 */
#define CAMERA_WIDTH        1640
#define CAMERA_HEIGHT       1232
#define FRAME_TIMEOUT_MS    2000
#define ADJUST_FRAMES       5       /* frames between steps of the automatics */
#define DEFAULT_EXPOSURE    1587    /* 30 ms */
#define DEFAULT_GAIN        200
#define REPORT_SECONDS      5.0
#define ISP_SETTINGS        "/usr/share/ti-vision-apps/dcc/imx219/"

static struct isp_sensor imx219 = {
    .dcc_id = 219,
    .bits = 10,
    .viss_file = ISP_SETTINGS "dcc_viss_10b_1640x1232.bin",
    .aewb_file = ISP_SETTINGS "dcc_2a_10b_1640x1232.bin",
};

struct options {
    int exposure;       /* -1: automatic, the same for the gain */
    int gain;
    int brightness;     /* percent, for the automatic exposure */
    bool isp;
    bool turned;
    bool verbose;
};

/* What changes the picture from frame to frame */
struct processing {
    struct converter converter;
    struct isp *isp;                /* NULL: the converter is used */
    struct isp_exposure taken;      /* exposure of the frames, for the ISP */
    double line_seconds;
    struct exposure exposure;
    bool automatic;
    unsigned int frames;
};

struct statistics {
    double since;
    double convert_seconds;
    double isp_seconds;         /* parts of convert_seconds */
    double balance_seconds;
    int shown;
    int dropped;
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
            "Live picture of the IMX219 camera on the HDMI display.\n"
            "\n"
            "  -c, --conversion HOW  cpu: on the processor (default), isp: "
            "in hardware\n"
            "  -b, --brightness N    brightness of the picture, 5-95 "
            "(default: 45)\n"
            "  -e, --exposure LINES  fixed exposure in lines of the sensor\n"
            "  -g, --gain N          fixed analogue gain, 0-232\n"
            "  -r, --rotate          turn the picture by 180 degrees\n"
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

/* 0: go on, 1: help was shown, -1: wrong arguments */
static int parse_options(int argc, char **argv, struct options *options)
{
    static const struct option names[] = {
        { "conversion", required_argument, NULL, 'c' },
        { "brightness", required_argument, NULL, 'b' },
        { "exposure", required_argument, NULL, 'e' },
        { "gain", required_argument, NULL, 'g' },
        { "rotate", no_argument, NULL, 'r' },
        { "verbose", no_argument, NULL, 'v' },
        { "help", no_argument, NULL, 'h' },
        { NULL, 0, NULL, 0 },
    };
    int option;

    while ((option = getopt_long(argc, argv, "c:b:e:g:rvh", names,
                                 NULL)) != -1) {
        switch (option) {
        case 'c':
            options->isp = strcmp(optarg, "isp") == 0;
            if (!options->isp && strcmp(optarg, "cpu") != 0) {
                fprintf(stderr, "Wrong conversion '%s'\n", optarg);
                return -1;
            }
            break;
        case 'b':
            if (number(optarg, 5, 95, &options->brightness) < 0) {
                fprintf(stderr, "Wrong brightness '%s'\n", optarg);
                return -1;
            }
            break;
        case 'e':
            if (number(optarg, 4, 65535, &options->exposure) < 0) {
                fprintf(stderr, "Wrong exposure '%s'\n", optarg);
                return -1;
            }
            break;
        case 'g':
            if (number(optarg, 0, 232, &options->gain) < 0) {
                fprintf(stderr, "Wrong gain '%s'\n", optarg);
                return -1;
            }
            break;
        case 'r':
            options->turned = true;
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
    if (optind < argc) {
        usage(stderr);
        return -1;
    }
    return 0;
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

static void report(struct statistics *statistics,
                   const struct processing *processing)
{
    double time = now();
    double seconds = time - statistics->since;

    if (seconds < REPORT_SECONDS) {
        return;
    }
    printf("%.1f fps, %d dropped, conversion %.1f ms\n",
           statistics->shown / seconds, statistics->dropped,
           statistics->shown > 0
               ? statistics->convert_seconds * 1000.0 / statistics->shown
               : 0.0);
    if (processing->isp != NULL && statistics->shown > 0) {
        double frames = statistics->shown;

        printf("  ISP %.1f ms, white balance %.1f ms, exposure "
               "%.1f ms\n",
               statistics->isp_seconds * 1000.0 / frames,
               statistics->balance_seconds * 1000.0 / frames,
               (statistics->convert_seconds - statistics->isp_seconds
                - statistics->balance_seconds) * 1000.0 / frames);
    }
    if (processing->automatic) {
        printf("exposure %d lines, gain %d\n", processing->exposure.lines,
               processing->exposure.gain);
    }
    fflush(stdout);
    *statistics = (struct statistics){ .since = time };
}

/*
 * The middle of the frame at half the size, in the middle of the screen. The
 * source is in cells of 2x2 pixels, so that the colours stay in place.
 */
static void place(const struct camera *camera, const struct display *display,
                  struct display_area *source, struct display_area *target)
{
    int width = smaller(camera->width / 2, display->mode.hdisplay) & ~1;
    int height = smaller(camera->height / 2, display->mode.vdisplay) & ~1;

    *target = (struct display_area){
        .x = (display->mode.hdisplay - width) / 2,
        .y = (display->mode.vdisplay - height) / 2,
        .width = width,
        .height = height,
    };
    *source = (struct display_area){
        .x = (camera->width / 2 - width) / 2 * 2,
        .y = (camera->height / 2 - height) / 2 * 2,
        .width = width * 2,
        .height = height * 2,
    };
}

/* Convert a frame into the back buffer on the CPU */
static void convert(const struct camera *camera, struct display *display,
                    const struct converter *converter, const uint16_t *frame)
{
    struct display_buffer *buffer = display_back(display);
    struct display_area source;
    struct display_area target;

    place(camera, display, &source, &target);
    convert_frame(converter,
                  frame + (size_t)source.y * camera->stride / sizeof(*frame)
                      + source.x,
                  camera->stride,
                  (uint32_t *)buffer->pixels
                      + (size_t)target.y * buffer->stride / sizeof(uint32_t)
                      + target.x,
                  buffer->stride, target.width, target.height);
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
        convert(camera, display, &processing->converter, frame);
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
    /* The IMX219 amplifies 256 / (256 - code) times */
    processing->taken.gain = 1024u * 256u / (256u - (unsigned int)gain);
    return 0;
}

/* Follow the light; a new exposure is seen a few frames later */
static int adjust(struct camera *camera, struct processing *processing,
                  unsigned int index, const uint16_t *frame)
{
    float brightness;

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
    brightness = exposure_measure(frame, camera->stride, camera->width,
                                  camera->height);
    if (processing->isp != NULL
        && isp_end_cpu(isp_raw_buffer(processing->isp, index)) < 0) {
        return -1;
    }
    if (!exposure_update(&processing->exposure, brightness)) {
        return 0;
    }
    return apply_exposure(camera, processing, processing->exposure.lines,
                          processing->exposure.gain);
}

/* Take the frame that is ready, if any */
static int handle_frame(struct camera *camera, struct display *display,
                        struct processing *processing,
                        struct statistics *statistics)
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
        double start = now();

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
    struct statistics statistics = { .since = now() };
    double last_frame = now();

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
            if (handle_frame(camera, display, processing, &statistics) < 0) {
                return -1;
            }
            last_frame = now();
        } else if (now() - last_frame > FRAME_TIMEOUT_MS / 1000.0) {
            fprintf(stderr, "No frames from the camera\n");
            return -1;
        }
        if (verbose) {
            report(&statistics, processing);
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
        return apply_exposure(camera, processing,
                              options->exposure < 0 ? DEFAULT_EXPOSURE
                                                    : options->exposure,
                              options->gain < 0 ? DEFAULT_GAIN
                                                : options->gain);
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
                              struct display *display, const struct isp *isp)
{
    struct display_picture pictures[DISPLAY_BUFFERS];
    struct display_area source;
    struct display_area target;

    _Static_assert(DISPLAY_BUFFERS == ISP_PICTURES, "one for each");
    for (unsigned int i = 0; i < DISPLAY_BUFFERS; i++) {
        const struct isp_buffer *buffer = isp_picture(isp, i);

        pictures[i] = (struct display_picture){
            .fd = buffer->fd,
            .stride = buffer->stride,
            .uv_offset = buffer->uv_offset,
        };
    }
    place(camera, display, &source, &target);
    return display_open_video(display, camera->width, camera->height,
                              pictures, &source, &target);
}

/* Take the screen and connect the devices */
static int open_output(struct camera *camera, struct display *display,
                       struct processing *processing, bool with_isp)
{
    if (!with_isp) {
        return camera_allocate(camera) < 0 ? -1 : display_open(display);
    }
    imx219.blue_first = camera->turned;
    processing->isp = isp_open(&imx219, camera->width, camera->height);
    if (processing->isp == NULL
        || share_with_camera(camera, processing->isp) < 0
        || display_open(display) < 0) {
        return -1;
    }
    if (share_with_display(camera, display, processing->isp) < 0) {
        display_close(display);
        return -1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    struct options options = { .exposure = -1, .gain = -1, .brightness = 45 };
    static struct processing processing;
    struct sigaction action = { .sa_handler = stop };
    struct camera camera;
    struct display display;
    int result = parse_options(argc, argv, &options);

    if (result != 0) {
        return result < 0 ? 2 : 0;
    }
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);

    if (camera_open(&camera, CAMERA_WIDTH, CAMERA_HEIGHT,
                    options.turned) < 0) {
        return 1;
    }
    result = -1;
    if (prepare(&camera, &processing, &options) == 0
        && open_output(&camera, &display, &processing, options.isp) == 0) {
        if (options.verbose) {
            printf("Camera %dx%d, display %s\n", camera.width, camera.height,
                   display.mode.name);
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
