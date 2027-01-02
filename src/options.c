/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    options.c
 * @brief   Arguments of the program
 */
#include "options.h"

#include <errno.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "message.h"

#define DEFAULT_PASSES      10
#define MAX_GAIN            22.3    /* of any sensor */
/* The scaler makes a frame of any sensor so small in two passes */
#define MIN_WINDOW_WIDTH    160
#define MIN_WINDOW_HEIGHT   120

static void usage(FILE *stream)
{
    fprintf(stream,
            "Usage: " PROGRAM " [options]\n"
            "       " PROGRAM " [options] --save-raw FILE\n"
            "       " PROGRAM " [options] --convert INPUT OUTPUT\n"
            "Live picture of a CSI camera on the HDMI display, or one "
            "frame in a file.\n"
            "\n"
            "  -C, --camera N        connector of the camera, 0 or 1 "
            "(default: the first\n"
            "                        one with a camera)\n"
            "  -2, --split           both cameras side by side; -C chooses the "
            "left one\n"
            "  -w, --window WxH+X+Y  the second camera in a window of this "
            "size and place\n"
            "                        above the first one, for example "
            "320x240+680+20; only\n"
            "                        with -c isp; -C chooses the first one\n"
            "  -l, --list            show the connected cameras\n"
            "  -c, --conversion HOW  cpu: on the processor (default), isp: "
            "in hardware\n"
            "  -f, --fit             show the whole frame with black bars, "
            "instead of\n"
            "                        filling the screen; only with -c isp\n"
            "  -b, --brightness N    brightness of the picture, 5-95 "
            "(default: 45)\n"
            "  -e, --exposure US     fixed exposure in microseconds\n"
            "  -g, --gain FACTOR     fixed analogue gain; IMX219: 1.0-10.67,\n"
            "                        IMX708: 1.12-16.0, IMX477: 1.0-22.26\n"
            "  -F, --focus N         fixed position of the lens, 0-1023, "
            "larger is nearer\n"
            "                        (default: automatic, if the lens can "
            "move)\n"
            "  -r, --rotate          turn the picture by 180 degrees\n"
            "  -S, --settings DIR    settings of the ISP (default: those "
            "of the camera in\n"
            "                        " RAWCAM_ISP_SETTINGS ")\n"
            "  -s, --save-raw FILE   save a raw frame of the camera\n"
            "  -x, --convert         convert the raw frame INPUT to the NV12 "
            "picture OUTPUT\n"
            "                        in the ISP; -e, -g and -r tell how it was "
            "taken\n"
            "                        (default: 30000 us, 1.0)\n"
            "  -t, --stats           statistics on the picture\n"
            "  -n, --passes N        passes of --convert through the ISP "
            "(default: 10)\n"
            "  -v, --verbose         frame rate and exposure every 5 "
            "seconds\n"
            "  -h, --help            this help\n"
            "\n"
            "Exposure and gain are automatic unless one of them is given.\n");
}

/* Who knows the word may read more */
static void help(const char *word)
{
    usage(stdout);
    if (word != NULL && strcasecmp(word, "rewind") == 0) {
        printf("\n"
               "      --vhs[=STANDARD]  PAL (default), SECAM or NTSC; with the "
               "ISP\n");
    }
}

/*
 * Take --vhs out of the arguments. getopt_long() must not know it: it would
 * name it for an abbreviation as --v.
 */
static int take_vhs(int *count, char **arguments, enum vhs_standard *standard)
{
    static const char *const names[] = {
        [VHS_PAL] = "PAL", [VHS_SECAM] = "SECAM", [VHS_NTSC] = "NTSC",
    };
    int kept = 1;

    for (int i = 1; i < *count; i++) {
        const char *name = arguments[i];

        if (strncmp(name, "--vhs", 5) != 0
            || (name[5] != '\0' && name[5] != '=')) {
            arguments[kept++] = arguments[i];
            continue;
        }
        name = name[5] == '=' ? name + 6 : names[VHS_PAL];
        *standard = VHS_OFF;
        for (int j = VHS_PAL; j <= VHS_NTSC; j++) {
            if (strcasecmp(name, names[j]) == 0) {
                *standard = (enum vhs_standard)j;
            }
        }
        if (*standard == VHS_OFF) {
            message_error("Wrong standard '%s'", name);
            return -1;
        }
    }
    arguments[kept] = NULL;
    *count = kept;
    return 0;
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

/* As in X11: the size and the upper left corner; odd numbers become even */
static int parse_window(const char *text, struct rawcam_area *window)
{
    int width;
    int height;
    int x;
    int y;
    int length = 0;

    if (sscanf(text, "%4dx%4d+%4d+%4d%n", &width, &height, &x, &y,
               &length) != 4
        || text[length] != '\0' || x < 0 || y < 0) {
        message_error("Wrong window '%s', it must be like 320x240+680+20",
                      text);
        return -1;
    }
    if (width < MIN_WINDOW_WIDTH || height < MIN_WINDOW_HEIGHT) {
        message_error("The window must have at least %dx%d pixels",
                      MIN_WINDOW_WIDTH, MIN_WINDOW_HEIGHT);
        return -1;
    }
    *window = (struct rawcam_area){
        x & ~1, y & ~1, width & ~1, height & ~1,
    };
    return 0;
}

/* Options that do not go together */
static int check(const struct options *options, bool split, bool convert)
{
    bool window = options->window.width > 0;

    if ((options->fit || window) && !options->isp) {
        message_error("--fit and --window need --conversion isp");
        return -1;
    }
    if (split && window) {
        message_error("Either --split or --window");
        return -1;
    }
    if (options->both && (convert || options->save != NULL
                          || options->camera.focus >= 0
                          || options->camera.directory != NULL)) {
        message_error("--split and --window do not work with --focus, "
                      "--settings, --save-raw\nand --convert");
        return -1;
    }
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
        options->camera.file = files[0];
        options->output = files[1];
    }
    return 0;
}

int options_parse(int argc, char **argv, struct options *options)
{
    static const struct option names[] = {
        { "camera", required_argument, NULL, 'C' },
        { "split", no_argument, NULL, '2' },
        { "window", required_argument, NULL, 'w' },
        { "list", no_argument, NULL, 'l' },
        { "conversion", required_argument, NULL, 'c' },
        { "fit", no_argument, NULL, 'f' },
        { "brightness", required_argument, NULL, 'b' },
        { "exposure", required_argument, NULL, 'e' },
        { "gain", required_argument, NULL, 'g' },
        { "focus", required_argument, NULL, 'F' },
        { "rotate", no_argument, NULL, 'r' },
        { "settings", required_argument, NULL, 'S' },
        { "save-raw", required_argument, NULL, 's' },
        { "convert", no_argument, NULL, 'x' },
        { "stats", no_argument, NULL, 't' },
        { "passes", required_argument, NULL, 'n' },
        { "verbose", no_argument, NULL, 'v' },
        { "help", optional_argument, NULL, 'h' },
        { NULL, 0, NULL, 0 },
    };
    bool convert = false;
    bool split = false;
    int option;

    *options = (struct options){
        .camera = RAWCAM_DEFAULTS,
        .passes = DEFAULT_PASSES,
    };
    options->camera.connector = ANY_CONNECTOR;
    if (take_vhs(&argc, argv, &options->vhs) < 0) {
        return -1;
    }
    while ((option = getopt_long(argc, argv, "C:2w:lc:fb:e:g:F:rS:s:xtn:vh",
                                 names, NULL)) != -1) {
        switch (option) {
        case 'C':
            if (number(optarg, 0, RAWCAM_CONNECTORS - 1,
                       &options->camera.connector) < 0) {
                message_error("Wrong camera '%s'", optarg);
                return -1;
            }
            break;
        case '2':
            split = true;
            options->both = true;
            break;
        case 'w':
            if (parse_window(optarg, &options->window) < 0) {
                return -1;
            }
            options->both = true;
            break;
        case 'l':
            options->list = true;
            break;
        case 'c':
            options->isp = strcmp(optarg, "isp") == 0;
            if (!options->isp && strcmp(optarg, "cpu") != 0) {
                message_error("Wrong conversion '%s'", optarg);
                return -1;
            }
            break;
        case 'f':
            options->fit = true;
            break;
        case 'b':
            if (number(optarg, 5, 95, &options->camera.brightness) < 0) {
                message_error("Wrong brightness '%s'", optarg);
                return -1;
            }
            break;
        case 'e':
            if (real_number(optarg, 1.0, 1e6,
                            &options->camera.exposure) < 0) {
                message_error("Wrong exposure '%s'", optarg);
                return -1;
            }
            break;
        case 'g':
            if (real_number(optarg, 1.0, MAX_GAIN,
                            &options->camera.gain) < 0) {
                message_error("Wrong gain '%s'", optarg);
                return -1;
            }
            break;
        case 'F':
            if (number(optarg, 0, RAWCAM_FOCUS_MAX,
                       &options->camera.focus) < 0) {
                message_error("Wrong focus '%s'", optarg);
                return -1;
            }
            break;
        case 'r':
            options->camera.turned = true;
            break;
        case 'S':
            options->camera.directory = optarg;
            break;
        case 's':
            options->save = optarg;
            break;
        case 'x':
            convert = true;
            break;
        case 't':
            options->statistics = true;
            options->camera.sharpness = true;
            break;
        case 'n':
            if (number(optarg, 1, 1000000, &options->passes) < 0) {
                message_error("Wrong number of passes '%s'", optarg);
                return -1;
            }
            break;
        case 'v':
            options->verbose = true;
            break;
        case 'h':
            help(optarg != NULL ? optarg : argv[optind]);
            return 1;
        default:
            usage(stderr);
            return -1;
        }
    }
    if (options->vhs != VHS_OFF) {
        options->isp = true;
    }
    options->camera.converter = options->isp || convert ? "vpac" : "cpu";
    if (options->save != NULL) {
        options->camera.converter = "none";
        options->camera.sharpness = false;
    }
    if (check(options, split, convert) < 0) {
        return -1;
    }
    return parse_files(argc - optind, argv + optind, convert, options);
}
