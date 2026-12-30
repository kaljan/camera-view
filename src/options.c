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

#include "focus.h"
#include "media.h"

#define MAX_GAIN            22.3    /* of any sensor */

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
            "                        " SETTINGS ")\n"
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

int options_parse(int argc, char **argv, struct options *options)
{
    static const struct option names[] = {
        { "camera", required_argument, NULL, 'C' },
        { "split", no_argument, NULL, '2' },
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
        { "help", no_argument, NULL, 'h' },
        { NULL, 0, NULL, 0 },
    };
    bool convert = false;
    int option;

    while ((option = getopt_long(argc, argv, "C:2lc:fb:e:g:F:rS:s:xtn:vh", names,
                                 NULL)) != -1) {
        switch (option) {
        case 'C':
            if (number(optarg, 0, MEDIA_CONNECTORS - 1,
                       &options->connector) < 0) {
                fprintf(stderr, "Wrong camera '%s'\n", optarg);
                return -1;
            }
            break;
        case '2':
            options->split = true;
            break;
        case 'l':
            options->list = true;
            break;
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
        case 'F':
            if (number(optarg, 0, FOCUS_MAX, &options->focus) < 0) {
                fprintf(stderr, "Wrong focus '%s'\n", optarg);
                return -1;
            }
            break;
        case 'r':
            options->turned = true;
            break;
        case 'S':
            options->settings = optarg;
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
    if (options->split && (convert || options->save != NULL
                           || options->focus >= 0
                           || options->settings != NULL)) {
        fprintf(stderr, "--split does not work with --focus, --settings,"
                " --save-raw and --convert\n");
        return -1;
    }
    return parse_files(argc - optind, argv + optind, convert, options);
}
