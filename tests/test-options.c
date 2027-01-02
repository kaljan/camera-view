/* SPDX-License-Identifier: GPL-2.0-only */
#include <string.h>
#include <unistd.h>

#include "check.h"
#include "options.h"

#define ARGUMENTS_MAX   16

/* The result of options_parse() for a line of words */
static int parse(const char *line, struct options *options)
{
    static char text[256];
    char *arguments[ARGUMENTS_MAX + 1] = { "camera-view" };
    int count = 1;

    snprintf(text, sizeof(text), "%s", line);
    for (char *word = strtok(text, " "); word != NULL && count < ARGUMENTS_MAX;
         word = strtok(NULL, " ")) {
        arguments[count++] = word;
    }
    arguments[count] = NULL;
    optind = 0;     /* glibc: start again */
    return options_parse(count, arguments, options);
}

int main(void)
{
    static const char *const wrong[] = {
        "-C 2", "-C x", "-c gpu", "-b 4", "-b 96", "-e 0", "-e nan", "-g 23",
        "-F 1024", "-n 0", "word", "--unknown", "-x one", "-x one two three",
        "-f", "-w 320x240+0+0", "-c isp -w 320x240", "-c isp -w 320x240+0+0x",
        "-c isp -w 100x240+0+0", "-c isp -w 320x240+0+-4",
        "-c isp --split -w 320x240+0+0", "--split -F 3", "--split -s file",
        "-s file -x one two",
    };
    struct options options;

    CHECK(parse("", &options) == 0);
    CHECK(!options.isp && !options.both && options.camera.file == NULL);
    CHECK(options.camera.connector == ANY_CONNECTOR);
    CHECK(strcmp(options.camera.converter, "cpu") == 0);
    CHECK(options.camera.exposure < 0 && options.camera.gain < 0);
    CHECK(options.camera.brightness == 45 && options.camera.focus < 0);

    CHECK(parse("-C 1 -c isp -f -r -t -v -b 50 -F 300", &options) == 0);
    CHECK(options.camera.connector == 1 && options.isp && options.fit);
    CHECK(strcmp(options.camera.converter, "vpac") == 0);
    CHECK(options.camera.turned && options.statistics && options.verbose);
    CHECK(options.camera.brightness == 50
          && options.camera.focus == 300);

    /* Odd numbers of a window become even */
    CHECK(parse("-c isp -w 321x181+681+21", &options) == 0);
    CHECK(options.both && options.window.width == 320
          && options.window.height == 180 && options.window.x == 680
          && options.window.y == 20);

    CHECK(parse("-x -e 30000 -g 9.48 in out", &options) == 0);
    CHECK(strcmp(options.camera.file, "in") == 0);
    CHECK(strcmp(options.output, "out") == 0);
    CHECK_NEAR(options.camera.exposure, 30000, 0);
    CHECK_NEAR(options.camera.gain, 9.48, 1e-9);

    CHECK(strcmp(options.camera.converter, "vpac") == 0);

    CHECK(parse("-s file", &options) == 0);
    CHECK(strcmp(options.camera.converter, "none") == 0);

    CHECK(parse("--help", &options) == 1);

    for (size_t i = 0; i < sizeof(wrong) / sizeof(wrong[0]); i++) {
        if (parse(wrong[i], &options) != -1) {
            fprintf(stderr, "accepted: %s\n", wrong[i]);
            check_failures++;
        }
    }
    return CHECK_RESULT();
}
