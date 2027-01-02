/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    statistics.h
 * @brief   Frame rate, times and the state of the board, as text
 */
#ifndef STATISTICS_H
#define STATISTICS_H

#include <stdbool.h>

#include "board.h"
#include "camera.h"
#include "converter.h"
#include "focus.h"
#include "panel.h"

/* Since the start */
struct statistics {
    double seconds;
    double convert_seconds;
    double isp_seconds;         /* parts of convert_seconds */
    double balance_seconds;
    double compose_seconds;     /* what is on the screen from it */
    int shown;
    int dropped;
};

/* The panel, and what it has already shown */
struct viewer {
    const struct camera *camera;
    struct statistics last;
    struct board_load load;
};

/* Print the frames since the last call, and the parts of their time */
void statistics_print(const struct statistics *total, struct statistics *last,
                      bool with_isp);

/* What the camera is set to */
struct settings {
    const struct frame_exposure *exposure;
    const struct focus *focus;
    const struct sharpness *sharpness;
};

/* Only the line with the focus, for turning a lens by hand */
void statistics_draw_focus(struct panel *panel, const struct viewer *viewer,
                           const struct settings *settings);

/* Fill the panel; the dropped frames are those since the start */
void statistics_draw(struct panel *panel, const struct statistics *total,
                     struct viewer *viewer, const struct settings *settings,
                     bool with_isp);

#endif
