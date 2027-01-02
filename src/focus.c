/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    focus.c
 * @brief   Automatic focus by the contrast in the middle of the frame
 *
 * The lens goes from far to near in equal steps until the contrast has clearly
 * passed its maximum, then to the maximum of the curve through the three best
 * places. After that it stays there until the contrast is another one and
 * steady again: something else is in front of the camera, and it does not move.
 */
#include "camera.h"
#include "focus.h"

#include <math.h>

#define WINDOW          3       /* the middle third, in both directions */
#define CELL            4       /* pixels; their average has less noise */
#define CELLS_MAX       512
#define STEP            32      /* the maximum is about 150 wide */

/*
 * In frames. With an exposure of a whole frame only the third one after a
 * movement is taken completely with the lens in its new place.
 */
#define STEP_FRAMES     3
#define JUMP_FRAMES     6       /* after a longer way */
#define WATCH_FRAMES    10

#define PASSED          0.6f    /* part of the maximum that is behind it */
#define PASSED_STEPS    2       /* so many times one after the other */
#define FLAT            1.3f    /* no maximum: nothing to focus on */
#define CHANGED         1.5f    /* times more or less contrast */
#define STEADY          1.15f
#define CHANGED_COUNT   3
#define SMALLEST        1e-9f

void focus_init(struct focus *focus, const struct sensor *sensor,
                int position)
{
    *focus = (struct focus){
        .state = FOCUS_WAIT,
        .far = sensor->focus_far,
        .near = sensor->focus_near,
        .position = position,
        .interval = 1,
    };
}

bool focus_searching(const struct focus *focus)
{
    return focus->state == FOCUS_SEARCH || focus->state == FOCUS_SETTLE;
}

bool focus_due(struct focus *focus)
{
    if (focus->state == FOCUS_FIXED || ++focus->frames < focus->interval) {
        return false;
    }
    focus->frames = 0;
    return true;
}

/* The green pixels of the cells of one line, without the black level */
static void read_cells(const uint16_t *raw, size_t stride, int count,
                       int32_t *cells)
{
    for (int i = 0; i < count; i++) {
        cells[i] = -CAMERA_BLACK_LEVEL * CELL * CELL / 2;
    }
    for (int y = 0; y < CELL; y++) {
        const uint16_t *line = raw + (size_t)y * stride / sizeof(*raw);

        for (int i = 0; i < count; i++) {
            for (int x = 1 - y % 2; x < CELL; x += 2) {
                cells[i] += line[i * CELL + x];
            }
        }
    }
}

float focus_measure(const uint16_t *raw, size_t stride, int width, int height)
{
    int32_t lines[2][CELLS_MAX];
    int columns = width / WINDOW / CELL;
    int rows = height / WINDOW / CELL;
    int left = (width - columns * CELL) / 2 & ~1;
    int top = (height - rows * CELL) / 2 & ~1;
    double squares = 0.0;
    double sum = 0.0;
    double count;

    if (columns > CELLS_MAX) {
        columns = CELLS_MAX;
    }
    for (int row = 0; row < rows; row++) {
        const int32_t *above = lines[(row + 1) % 2];
        int32_t *cells = lines[row % 2];
        size_t y = (size_t)(top + row * CELL);

        read_cells(raw + y * stride / sizeof(*raw) + left, stride, columns,
                   cells);
        for (int i = 1; row > 0 && i < columns; i++) {
            double across = cells[i] - cells[i - 1];
            double down = cells[i] - above[i];

            squares += across * across + down * down;
            sum += cells[i];
        }
    }
    count = (double)(rows - 1) * (columns - 1);
    if (sum < count) {
        sum = count;        /* black */
    }
    return (float)(squares * count / (sum * sum)) + SMALLEST;
}

static bool differ(float a, float b, float times)
{
    return a > b * times || b > a * times;
}

/* The interval is that up to the first measurement in the new state */
static void enter(struct focus *focus, enum focus_state state, int interval)
{
    focus->state = state;
    focus->interval = interval;
}

static bool start_search(struct focus *focus)
{
    enter(focus, FOCUS_SEARCH, JUMP_FRAMES);
    focus->before = focus->position;
    focus->position = focus->far;
    focus->count = 0;
    focus->best = 0;
    return true;
}

static bool is_passed(const struct focus *focus)
{
    float limit = focus->contrast[focus->best] * PASSED;

    if (focus->count - 1 - focus->best < PASSED_STEPS) {
        return false;
    }
    for (int i = focus->count - PASSED_STEPS; i < focus->count; i++) {
        if (focus->contrast[i] > limit) {
            return false;
        }
    }
    return true;
}

/* The logarithm of the contrast is near its maximum almost a parabola */
static int find_maximum(const struct focus *focus)
{
    const float *best = &focus->contrast[focus->best];
    float lowest = *best;
    float before;
    float after;

    for (int i = 0; i < focus->count; i++) {
        lowest = fminf(lowest, focus->contrast[i]);
    }
    if (*best < lowest * FLAT) {
        return focus->before;
    }
    if (focus->best == 0 || focus->best == focus->count - 1) {
        return focus->far + focus->best * STEP;
    }
    before = logf(best[0] / best[-1]);
    after = logf(best[0] / best[1]);
    if (before + after <= 0.0f) {
        return focus->far + focus->best * STEP;
    }
    return focus->far + focus->best * STEP
           + (int)lroundf(STEP * (before - after) / (before + after) / 2.0f);
}

static bool search(struct focus *focus, float contrast)
{
    focus->contrast[focus->count] = contrast;
    if (contrast > focus->contrast[focus->best]) {
        focus->best = focus->count;
    }
    focus->count++;
    if (focus->count < FOCUS_STEPS && focus->position + STEP <= focus->near
        && !is_passed(focus)) {
        focus->position += STEP;
        focus->interval = STEP_FRAMES;
        return true;
    }
    focus->position = find_maximum(focus);
    enter(focus, FOCUS_SETTLE, JUMP_FRAMES);
    return true;
}

static void start_watch(struct focus *focus, float contrast)
{
    enter(focus, FOCUS_WATCH, WATCH_FRAMES);
    focus->reference = contrast;
    focus->previous = contrast;
    focus->changed = 0;
}

static bool watch(struct focus *focus, float contrast)
{
    bool steady = !differ(contrast, focus->previous, STEADY);

    focus->previous = contrast;
    if (!steady || !differ(contrast, focus->reference, CHANGED)) {
        focus->changed = 0;
        return false;
    }
    return ++focus->changed >= CHANGED_COUNT ? start_search(focus) : false;
}

bool focus_update(struct focus *focus, float contrast, bool light)
{
    switch (focus->state) {
    case FOCUS_WAIT:
        return light ? start_search(focus) : false;
    case FOCUS_SEARCH:
        return search(focus, contrast);
    case FOCUS_SETTLE:
        start_watch(focus, contrast);
        return false;
    case FOCUS_WATCH:
        if (light) {
            return watch(focus, contrast);
        }
        focus->changed = 0;
        return false;
    case FOCUS_FIXED:
        break;
    }
    return false;
}
