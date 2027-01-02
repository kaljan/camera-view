/* SPDX-License-Identifier: GPL-2.0-only */
#include "check.h"
#include "cpu/convert.h"

#define WIDTH   64
#define HEIGHT  32

/* Red, green and blue of every cell; the value 64 is black */
static void fill(uint16_t *raw, int red, int green, int blue)
{
    for (int y = 0; y < HEIGHT; y++) {
        for (int x = 0; x < WIDTH; x++) {
            int value = (x + y) % 2 != 0 ? green : y % 2 == 0 ? red : blue;

            raw[y * WIDTH + x] = (uint16_t)value;
        }
    }
}

static uint32_t convert(const struct convert *tables, const uint16_t *raw)
{
    uint32_t pixels[WIDTH / 2 * HEIGHT / 2];

    convert_frame(tables, raw, WIDTH * sizeof(*raw), pixels,
                  WIDTH / 2 * sizeof(*pixels), WIDTH / 2, HEIGHT / 2);
    for (int i = 1; i < WIDTH / 2 * HEIGHT / 2; i++) {
        CHECK(pixels[i] == pixels[0]);
    }
    return pixels[0];
}

int main(void)
{
    static struct convert tables;
    static uint16_t raw[WIDTH * HEIGHT];
    uint32_t pixel;

    convert_init(&tables, false);
    fill(raw, 1023, 64, 64);
    CHECK(convert(&tables, raw) == 0xff0000);
    fill(raw, 64, 1023, 64);
    CHECK(convert(&tables, raw) == 0x00ff00);
    fill(raw, 64, 64, 1023);
    CHECK(convert(&tables, raw) == 0x0000ff);
    fill(raw, 0, 0, 0);
    CHECK(convert(&tables, raw) == 0);

    /* The colours change places if the frame begins with blue */
    convert_init(&tables, true);
    fill(raw, 1023, 64, 64);
    CHECK(convert(&tables, raw) == 0x0000ff);

    /* After a while a grey scene in coloured light is grey */
    convert_init(&tables, false);
    fill(raw, 264, 464, 364);
    for (int i = 0; i < 100; i++) {
        convert_balance(&tables, raw, WIDTH * sizeof(*raw), WIDTH, HEIGHT);
    }
    pixel = convert(&tables, raw);
    CHECK_NEAR(pixel >> 16, pixel >> 8 & 0xff, 1);
    CHECK_NEAR(pixel & 0xff, pixel >> 8 & 0xff, 1);

    /* Black and white tell nothing about the light */
    fill(raw, 64, 64, 64);
    convert_balance(&tables, raw, WIDTH * sizeof(*raw), WIDTH, HEIGHT);
    fill(raw, 1023, 1023, 1023);
    convert_balance(&tables, raw, WIDTH * sizeof(*raw), WIDTH, HEIGHT);
    fill(raw, 264, 464, 364);
    CHECK(convert(&tables, raw) == pixel);
    return CHECK_RESULT();
}
