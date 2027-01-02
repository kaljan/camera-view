/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    statistics.c
 * @brief   Frame rate, times and the state of the board, as text
 */
#define _DEFAULT_SOURCE

#include "statistics.h"

#include <stdio.h>
#include <time.h>

#define MIDDLE  13      /* column of the second value of a line */

enum row {
    ROW_CLOCK, ROW_CAMERA, ROW_RATE, ROW_TIMES, ROW_EXPOSURE, ROW_FOCUS,
    ROW_PROCESSOR, ROW_FAN,
};

/* What was counted since the last call for the same viewer */
static struct statistics since_last(const struct statistics *total,
                                    struct statistics *last)
{
    struct statistics part = {
        .seconds = total->seconds - last->seconds,
        .convert_seconds = total->convert_seconds - last->convert_seconds,
        .isp_seconds = total->isp_seconds - last->isp_seconds,
        .balance_seconds = total->balance_seconds - last->balance_seconds,
        .compose_seconds = total->compose_seconds - last->compose_seconds,
        .shown = total->shown - last->shown,
        .dropped = total->dropped - last->dropped,
    };

    *last = *total;
    return part;
}

/* A part of the time in milliseconds for one frame */
static double per_frame(double seconds, const struct statistics *part)
{
    return part->shown > 0 ? seconds * 1000.0 / part->shown : 0.0;
}

void statistics_print(const struct statistics *total, struct statistics *last,
                      bool with_isp)
{
    struct statistics part = since_last(total, last);

    printf("%.1f fps, %d dropped, conversion %.1f ms\n",
           part.shown / part.seconds, part.dropped,
           per_frame(part.convert_seconds, &part));
    if (with_isp) {
        printf("  ISP %.1f ms, white balance %.1f ms, exposure "
               "%.1f ms",
               per_frame(part.isp_seconds, &part),
               per_frame(part.balance_seconds, &part),
               per_frame(part.convert_seconds - part.isp_seconds
                             - part.balance_seconds - part.compose_seconds,
                         &part));
        if (part.compose_seconds > 0.0) {
            printf(", common picture %.1f ms",
                   per_frame(part.compose_seconds, &part));
        }
        printf("\n");
    }
}

/* A value and its name; -1 is a value that the board does not have */
static void print_board(struct panel *panel, struct board_load *load)
{
    double percent = board_load(load);
    int degrees = board_temperature();
    int turns = board_fan();
    int column = panel_print(panel, ROW_PROCESSOR, 0, PANEL_NAME, "CPU ");

    if (percent >= 0.0) {
        panel_print(panel, ROW_PROCESSOR, column, PANEL_VALUE, "%.1f %%",
                    percent);
    }
    if (degrees >= 0) {
        panel_print(panel, ROW_PROCESSOR, MIDDLE, PANEL_VALUE,
                    "%d " FONT_DEGREE "C", degrees);
    }
    column = panel_print(panel, ROW_FAN, 0, PANEL_NAME, "Fan ");
    if (turns >= 0) {
        panel_print(panel, ROW_FAN, column, PANEL_VALUE, "%d rpm", turns);
    }
}

static void print_camera(struct panel *panel, const struct rawcam_info *camera)
{
    int column = panel_print(panel, ROW_CAMERA, 0, PANEL_VALUE, "%s%s%s  ",
                             camera->sensor,
                             camera->variant[0] != '\0' ? " " : "",
                             camera->variant);

    panel_print(panel, ROW_CAMERA, column, PANEL_NAME, "CSI%d",
                camera->connector);
}

/* The percentage is the part of the best contrast since the start */
static void print_sharpness(struct panel *panel,
                            const struct rawcam_state *state)
{
    int column = panel_print(panel, ROW_FOCUS, 0, PANEL_NAME, "Sharp ");

    if (state->sharpness_best <= 0.0f) {
        return;
    }
    panel_print(panel, ROW_FOCUS, column, PANEL_VALUE, "%.1f",
                (double)state->sharpness * 1000.0);
    panel_print(panel, ROW_FOCUS, MIDDLE, PANEL_VALUE, "%.0f %%",
                (double)(state->sharpness / state->sharpness_best) * 100.0);
}

static void print_focus(struct panel *panel, const struct rawcam_state *state)
{
    int column = panel_print(panel, ROW_FOCUS, 0, PANEL_NAME, "Focus ");

    panel_print(panel, ROW_FOCUS, column, PANEL_VALUE, "%d", state->focus);
    if (state->focus_automatic) {
        panel_print(panel, ROW_FOCUS, MIDDLE, PANEL_NAME,
                    state->focus_ready ? "auto" : "search");
    }
}

void statistics_draw_focus(struct panel *panel, struct viewer *viewer,
                           const struct rawcam_state *state)
{
    viewer->sharpness = state->sharpness;
    panel_clear_row(panel, ROW_FOCUS);
    if (state->focus < 0) {
        print_sharpness(panel, state);
    } else {
        print_focus(panel, state);
    }
}

static void print_frames(struct panel *panel, const struct statistics *part,
                         int dropped, const struct rawcam_state *state,
                         bool with_isp)
{
    char text[16];
    time_t date = time(NULL);
    int column;

    strftime(text, sizeof(text), "%H:%M:%S", localtime(&date));
    panel_print(panel, ROW_CLOCK, 0, PANEL_VALUE, "%s", text);

    column = panel_print(panel, ROW_RATE, 0, PANEL_VALUE, "%.1f ",
                         part->shown / part->seconds);
    panel_print(panel, ROW_RATE, column, PANEL_NAME, "fps");
    column = panel_print(panel, ROW_RATE, MIDDLE, PANEL_VALUE, "%d ", dropped);
    panel_print(panel, ROW_RATE, column, PANEL_NAME, "dropped");

    if (with_isp) {
        column = panel_print(panel, ROW_TIMES, 0, PANEL_NAME, "ISP ");
        panel_print(panel, ROW_TIMES, column, PANEL_VALUE, "%.1f ms",
                    per_frame(part->isp_seconds, part));
    }
    column = panel_print(panel, ROW_TIMES, with_isp ? MIDDLE : 0, PANEL_NAME,
                         "Frame ");
    panel_print(panel, ROW_TIMES, column, PANEL_VALUE, "%.1f ms",
                per_frame(part->convert_seconds, part));

    column = panel_print(panel, ROW_EXPOSURE, 0, PANEL_NAME, "Exp ");
    panel_print(panel, ROW_EXPOSURE, column, PANEL_VALUE, "%.1f ms",
                state->exposure / 1000.0);
    column = panel_print(panel, ROW_EXPOSURE, MIDDLE, PANEL_NAME, "Gain ");
    panel_print(panel, ROW_EXPOSURE, column, PANEL_VALUE, "%.2f",
                state->gain);
}

void statistics_draw(struct panel *panel, const struct statistics *total,
                     struct viewer *viewer, const struct rawcam_state *state,
                     bool with_isp)
{
    struct statistics part = since_last(total, &viewer->last);

    panel_clear(panel);
    print_camera(panel, viewer->camera);
    print_frames(panel, &part, total->dropped, state, with_isp);
    statistics_draw_focus(panel, viewer, state);
    print_board(panel, &viewer->load);
}
