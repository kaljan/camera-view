/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    vhs.c
 * @brief   Rewind to 1987
 *
 * The recorder keeps about 3 MHz of the brightness and 0.5 MHz of the colour:
 * the first becomes soft, the second very soft and late. Each line starts at a
 * slightly wrong time. At the bottom the heads change, and there the lines are
 * torn. What happens to the colour depends on the standard:
 *
 * PAL    each line is averaged with the one before, so errors of the hue cancel
 * NTSC   the hue wanders, and there are fewer lines
 * SECAM  the lines carry red and blue by turns, in frequency modulation: sharp
 *        edges and dark places burn in these colours
 */
#define _DEFAULT_SOURCE

#include "vhs.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "font.h"
#include "message.h"

#define YEAR            1987
#define FRAME_RATE      30
#define HEAD_LINES      12      /* torn at the bottom */
#define BAND_LINES      36      /* of the tracking error */
#define BAND_PERIOD     (14 * FRAME_RATE)
#define BAND_FRAMES     (4 * FRAME_RATE)
#define COLOUR_EARLY    6       /* makes up for a part of the delay */
#define FIRE_EDGE       34      /* steps of the brightness that burn */
#define MARGIN          32      /* of the texts */
#define TEXT_SCALE      2
#define TEXT_WIDTH      (FONT_WIDTH * TEXT_SCALE)
#define TEXT_HEIGHT     (FONT_HEIGHT * TEXT_SCALE)

/* What is wrong with one line */
struct fault {
    int shift;                  /* to the right, in 1/256 pixels */
    int noise;                  /* 1/64 of the values in the table */
};

static uint32_t random_number(struct vhs_head *head)
{
    head->random ^= head->random << 13;
    head->random ^= head->random >> 17;
    head->random ^= head->random << 5;
    return head->random;
}

/* From -limit to limit */
static int random_around(struct vhs_head *head, int limit)
{
    return (int)(random_number(head) % (2 * (uint32_t)limit + 1)) - limit;
}

static const int8_t *random_noise(struct vhs_head *head)
{
    return head->vhs->noise
           + random_number(head) % (VHS_NOISE - VHS_WIDTH_MAX);
}

static uint8_t clamp(int value)
{
    return (uint8_t)(value < 0 ? 0 : value > 255 ? 255 : value);
}

/* The noise of a tape is stretched along the lines */
static void make_noise(struct vhs *vhs)
{
    int smooth = 0;

    for (int i = 0; i < VHS_NOISE; i++) {
        int value = random_around(&vhs->heads[0], 127)
                    + random_around(&vhs->heads[0], 127);

        smooth += (value - smooth) / 2;
        vhs->noise[i] = (int8_t)(smooth / 2);
    }
}

static struct fault find_fault(struct vhs_head *head, int y)
{
    const struct vhs *vhs = head->vhs;
    int height = vhs->picture.height;
    int from_band = y - vhs->band;
    int from_heads = y - (height - HEAD_LINES);
    struct fault fault = { .noise = 9 };

    head->wander += random_around(head, 40) - head->wander / 16;
    fault.shift = head->wander
                  + (int)(150.0f * sinf((float)y * 0.013f
                                        + (float)vhs->frames * 0.11f));
    if (from_band >= 0 && from_band < BAND_LINES) {
        int depth = from_band < BAND_LINES / 2 ? from_band
                                               : BAND_LINES - from_band;

        fault.shift += depth * 160 + random_around(head, 500);
        fault.noise += depth * 4;
    }
    if (from_heads >= 0) {
        fault.shift += from_heads * from_heads * 90
                       + random_around(head, 700);
        fault.noise += 30;
    }
    return fault;
}

/* Copy a line with its shift; the edges of the picture are black */
static void read_line(uint8_t *restrict line, const uint8_t *restrict input,
                      int shift, int width)
{
    int whole = shift >> 8;     /* also for negative ones downwards */
    int part = shift & 255;
    int first = whole + 1 > 0 ? whole + 1 : 0;
    int last = whole < 0 ? width + whole : width;

    if (first > width) {
        first = width;
    }
    memset(line, 0, (size_t)first);
    for (int x = first; x < last; x++) {
        line[x] = (uint8_t)((input[x - whole] * (256 - part)
                             + input[x - whole - 1] * part) >> 8);
    }
    memset(line + last, 0, (size_t)(width - last));
}

/* Less bandwidth; 'soft' has VHS_EDGE more pixels before the line */
static void soften(uint8_t *restrict soft, const uint8_t *restrict line,
                   int width)
{
    memset(soft, line[0], VHS_EDGE + 2);
    soft += VHS_EDGE;
    for (int x = 2; x < width - 2; x++) {
        soft[x] = (uint8_t)((line[x - 2] + line[x + 2]
                             + 4 * (line[x - 1] + line[x + 1])
                             + 6 * line[x]) >> 4);
    }
    memcpy(soft + width - 2, line + width - 2, 2);
}

/* The recorder makes the edges sharp again, too much on their right side */
static void write_line(uint8_t *restrict output, const uint8_t *restrict soft,
                       const int8_t *restrict noise, int amount, int light,
                       int width)
{
    for (int x = 0; x < width; x++) {
        int value = soft[x + VHS_EDGE] + ((soft[x + VHS_EDGE] - soft[x]) >> 2);

        output[x] = clamp(((value * light) >> 8) + 10
                          + ((noise[x] * amount) >> 6));
    }
}

static void play_luma(struct vhs_head *head, int y)
{
    const struct vhs_picture *picture = &head->vhs->picture;
    const struct fault fault = find_fault(head, y);
    uint8_t *output = picture->luma + (size_t)y * picture->stride;
    int width = picture->width;

    /* 480 lines instead of 576: each fifth one is the same as before */
    if (head->vhs->standard != VHS_NTSC || y % 5 != 4 || y == head->first) {
        read_line(head->line, output, fault.shift, width);
        soften(head->soft, head->line, width);
    }
    /* The lines of the tube */
    write_line(output, head->soft, random_noise(head), fault.noise,
               y % 2 == 0 ? 236 : 218, width);
}

/* Places where the tape has lost its coating */
static void drop_out(struct vhs_head *head, const struct vhs_picture *picture)
{
    int count = (int)(random_number(head) % 5) - 1;

    for (int i = 0; i < count; i++) {
        int y = (int)(random_number(head) % (uint32_t)picture->height);
        int x = (int)(random_number(head) % (uint32_t)picture->width);
        int length = 12 + (int)(random_number(head) % 110);
        uint8_t *line = picture->luma + (size_t)y * picture->stride;

        for (int j = 0; j < length && x + j < picture->width; j++) {
            line[x + j] = clamp(line[x + j] + 190 * (length - j) / length);
        }
    }
}

/* A filter that looks only at what has been: about a fifth of the news */
static int follow(int value, int target)
{
    return value + (((target - value) * 51) >> 8);
}

/* The colour of two lines. It lags behind the brightness by the filters */
static void read_colour(struct vhs_head *head, const uint8_t *restrict input,
                        int width, int strength)
{
    const int8_t *blue_noise = random_noise(head);
    const int8_t *red_noise = random_noise(head);
    int16_t *restrict blue = head->colour[0];
    int16_t *restrict red = head->colour[1];
    int state[4] = { 0 };

    for (int x = 0; x < width; x++) {
        int from = x + COLOUR_EARLY < width ? x + COLOUR_EARLY : width - 1;

        state[0] = follow(state[0], (input[2 * from] - 128) * 64
                                        + blue_noise[x] * strength);
        state[1] = follow(state[1], state[0]);
        state[2] = follow(state[2], (input[2 * from + 1] - 128) * 64
                                        + red_noise[x] * strength);
        state[3] = follow(state[3], state[2]);
        blue[x] = (int16_t)state[1];
        red[x] = (int16_t)state[3];
    }
}

static void write_colour(uint8_t *restrict output,
                         const int16_t *restrict blue,
                         const int16_t *restrict red, int width)
{
    for (int x = 0; x < width; x++) {
        output[2 * x] = clamp((blue[x] >> 6) + 128);
        output[2 * x + 1] = clamp((red[x] >> 6) + 128);
    }
}

static void play_pal(struct vhs_head *head, uint8_t *output, int width)
{
    for (int i = 0; i < 2; i++) {
        int16_t *restrict colour = head->colour[i];
        int16_t *restrict before = head->before[i];

        for (int x = 0; x < width; x++) {
            int now = colour[x];

            colour[x] = (int16_t)((now + before[x]) * 7 / 16);
            before[x] = (int16_t)now;
        }
    }
    write_colour(output, head->colour[0], head->colour[1], width);
}

static void play_ntsc(struct vhs_head *head, uint8_t *output, int width)
{
    float time = (float)head->vhs->frames / FRAME_RATE;
    float angle = 0.20f * sinf(time * 0.9f) + 0.12f * sinf(time * 2.3f)
                  + (float)random_around(head, 100) * 0.0007f;
    int along = (int)(cosf(angle) * 290.0f);
    int across = (int)(sinf(angle) * 290.0f);
    int16_t *restrict blue = head->colour[0];
    int16_t *restrict red = head->colour[1];

    for (int x = 0; x < width; x++) {
        int b = blue[x];
        int r = red[x];

        blue[x] = (int16_t)((b * along - r * across) >> 8);
        red[x] = (int16_t)((b * across + r * along) >> 8);
    }
    write_colour(output, blue, red, width);
}

/* One of the colours is always that of the line before */
static void play_secam(struct vhs_head *head, uint8_t *output,
                       const uint8_t *luma, int y, int width)
{
    int turn = y / 2 % 2;
    int16_t *colour = head->colour[turn];
    const int8_t *noise = random_noise(head);
    int fire = 0;

    for (int x = 2; x < width; x++) {
        int step = luma[2 * x] - luma[2 * x - 4];

        /* Not each edge burns in each line */
        if ((step > FIRE_EDGE || step < -FIRE_EDGE) && noise[x / 8] > 6) {
            fire = (step > 0 ? 1 : -1) * (2600 + noise[x] * 40);
        }
        /* The noise is the greatest where it is dark */
        colour[x] = (int16_t)(colour[x] + fire
                              + (luma[2 * x] < 50 ? noise[x / 4] * 14 : 0));
        fire = fire * 15 / 16;
    }
    memcpy(head->before[turn], colour, (size_t)width * sizeof(*colour));
    write_colour(output, head->before[0], head->before[1], width);
}

static void play_chroma(struct vhs_head *head, int y)
{
    const struct vhs_picture *picture = &head->vhs->picture;
    enum vhs_standard standard = head->vhs->standard;
    uint8_t *output = picture->chroma + (size_t)y / 2 * picture->stride;
    int width = picture->width / 2;

    read_colour(head, output, width, standard == VHS_NTSC ? 22 : 16);
    if (standard == VHS_PAL) {
        play_pal(head, output, width);
    } else if (standard == VHS_NTSC) {
        play_ntsc(head, output, width);
    } else {
        play_secam(head, output, picture->luma + (size_t)y * picture->stride,
                   y, width);
    }
}

/* A square of white or black, without colour */
static void draw_dot(const struct vhs_picture *picture, int x, int y,
                     uint8_t light)
{
    for (int i = 0; i < TEXT_SCALE; i++) {
        size_t line = (size_t)(y + i);

        memset(picture->luma + line * picture->stride + x, light, TEXT_SCALE);
        memset(picture->chroma + line / 2 * picture->stride + (x & ~1), 128, 2);
    }
}

/* Whether a dot of the sign belongs to it; '>' is the sign of the key */
static bool is_dot(char character, int x, int y)
{
    int half = FONT_HEIGHT / 2;

    if (character == '>') {
        return x < FONT_WIDTH - 1 && y >= 5 && y <= 19
               && x * 7 <= (FONT_WIDTH - 2) * (7 - (y > half ? y - half
                                                              : half - y));
    }
    return font_glyphs[character - FONT_FIRST][y] >> (FONT_WIDTH - 1 - x) & 1;
}

static void draw_sign(const struct vhs_picture *picture, char sign, int left,
                      int top, uint8_t light)
{
    for (int y = 0; y < FONT_HEIGHT; y++) {
        for (int x = 0; x < FONT_WIDTH; x++) {
            if (is_dot(sign, x, y)) {
                draw_dot(picture, left + x * TEXT_SCALE, top + y * TEXT_SCALE,
                         light);
            }
        }
    }
}

/* White with a dark edge, because the picture may be bright */
static void draw_text(const struct vhs_picture *picture, int left, int top,
                      const char *text)
{
    if (left < TEXT_SCALE || top < TEXT_SCALE
        || left + ((int)strlen(text) + 1) * TEXT_WIDTH > picture->width
        || top + TEXT_HEIGHT + TEXT_SCALE > picture->height) {
        return;
    }
    for (int i = 0; i < 9; i++) {
        for (int j = 0; text[j] != '\0'; j++) {
            draw_sign(picture, text[j],
                      left + j * TEXT_WIDTH + (i % 3 - 1) * TEXT_SCALE,
                      top + (i / 3 - 1) * TEXT_SCALE, 16);
        }
    }
    for (int j = 0; text[j] != '\0'; j++) {
        draw_sign(picture, text[j], left + j * TEXT_WIDTH, top, 235);
    }
}

/* The clock of the camera; it is on the tape too */
static void draw_date(const struct vhs_picture *picture)
{
    static const char *const months[] = {
        "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
        "JUL", "AUG", "SEP", "OCT", "NOV", "DEC",
    };
    time_t now = time(NULL);
    struct tm date;
    char text[32];
    int bottom = picture->height - MARGIN;

    localtime_r(&now, &date);
    snprintf(text, sizeof(text), "%s.%2d %d", months[date.tm_mon],
             date.tm_mday, YEAR);
    draw_text(picture,
              picture->width - MARGIN - (int)strlen(text) * TEXT_WIDTH,
              bottom - TEXT_HEIGHT, text);
    snprintf(text, sizeof(text), "%s %2d:%02d", date.tm_hour < 12 ? "AM" : "PM",
             (date.tm_hour + 11) % 12 + 1, date.tm_min);
    draw_text(picture,
              picture->width - MARGIN - (int)strlen(text) * TEXT_WIDTH,
              bottom - 2 * TEXT_HEIGHT, text);
}

/* It comes now and then, and moves up */
static void move_band(struct vhs *vhs, int height)
{
    int frame = (int)(vhs->frames % BAND_PERIOD);

    vhs->band = frame < BAND_FRAMES
                    ? height - frame * (height + BAND_LINES) / BAND_FRAMES
                    : height;
}

/*
 * The lines before those of a head are needed for the colour of its first one.
 * Later the other head may have changed them already.
 */
static void place_head(struct vhs_head *head, int first, int last)
{
    const struct vhs_picture *picture = &head->vhs->picture;
    int line = first / 2 > 0 ? first / 2 - 1 : 0;

    head->first = first;
    head->last = last;
    read_colour(head, picture->chroma + (size_t)line * picture->stride,
                picture->width / 2, 0);
    memcpy(head->before, head->colour, sizeof(head->before));
}

static void play_half(struct vhs_head *head)
{
    for (int y = head->first; y < head->last; y++) {
        play_luma(head, y);
        if (y % 2 == 1) {
            play_chroma(head, y - 1);
        }
    }
}

static void *run_second_head(void *data)
{
    struct vhs *vhs = data;

    for (;;) {
        while (sem_wait(&vhs->start) < 0) {
            /* A signal */
        }
        if (vhs->stopping) {
            return NULL;
        }
        play_half(&vhs->heads[1]);
        sem_post(&vhs->done);
    }
}

int vhs_open(struct vhs *vhs, enum vhs_standard standard, bool caption_below)
{
    int error;

    *vhs = (struct vhs){
        .standard = standard,
        .caption_below = caption_below,
    };
    if (standard == VHS_OFF) {
        return 0;
    }
    for (int i = 0; i < VHS_HEADS; i++) {
        vhs->heads[i].vhs = vhs;
        vhs->heads[i].random = 19870101 + (uint32_t)i;
    }
    make_noise(vhs);
    sem_init(&vhs->start, 0, 0);
    sem_init(&vhs->done, 0, 0);
    error = pthread_create(&vhs->thread, NULL, run_second_head, vhs);
    if (error != 0) {
        message_error("Cannot start a thread: %s", strerror(error));
        return -1;
    }
    vhs->running = true;
    return 0;
}

void vhs_close(struct vhs *vhs)
{
    if (vhs->running) {
        vhs->stopping = true;
        sem_post(&vhs->start);
        pthread_join(vhs->thread, NULL);
        vhs->running = false;
    }
}

void vhs_play(struct vhs *vhs, const struct vhs_picture *picture)
{
    int height = picture->height;
    int middle = height / 4 * 2;

    vhs->picture = *picture;
    draw_date(picture);
    move_band(vhs, height);
    place_head(&vhs->heads[0], 0, middle);
    place_head(&vhs->heads[1], middle, height);
    sem_post(&vhs->start);
    play_half(&vhs->heads[0]);
    while (sem_wait(&vhs->done) < 0) {
        /* A signal */
    }
    drop_out(&vhs->heads[0], picture);
    /* From the recorder itself, so it is clear */
    draw_text(picture, MARGIN,
              vhs->caption_below ? height - MARGIN - TEXT_HEIGHT : MARGIN,
              "PLAY >");
    vhs->frames++;
}
