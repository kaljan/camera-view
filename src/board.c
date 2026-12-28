/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    board.c
 * @brief   Load, temperature and fan of the board
 *
 * The devices are found by name: their numbers may change between boots.
 */
#include "board.h"

#include <stdio.h>
#include <string.h>

#define DEVICES_MAX     16
#define FAN_DRIVER      "pwmfan"

static int read_number(const char *format, int device)
{
    char path[64];
    FILE *file;
    int value = -1;

    snprintf(path, sizeof(path), format, device);
    file = fopen(path, "r");
    if (file == NULL) {
        return -1;
    }
    if (fscanf(file, "%d", &value) != 1) {
        value = -1;
    }
    fclose(file);
    return value;
}

double board_load(struct board_load *last)
{
    /* user, nice, system, idle, iowait, irq, softirq, steal */
    unsigned long long times[8] = { 0 };
    struct board_load total = { 0 };
    double result = -1.0;
    FILE *file = fopen("/proc/stat", "r");

    if (file == NULL) {
        return -1.0;
    }
    if (fscanf(file, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", &times[0],
               &times[1], &times[2], &times[3], &times[4], &times[5],
               &times[6], &times[7]) == 8) {
        for (int i = 0; i < 8; i++) {
            total.all += times[i];
        }
        total.busy = total.all - times[3] - times[4];
        if (total.all > last->all && total.busy >= last->busy) {
            result = (double)(total.busy - last->busy) * 100.0
                     / (double)(total.all - last->all);
        }
        *last = total;
    }
    fclose(file);
    return result;
}

int board_temperature(void)
{
    int hottest = -1;

    for (int i = 0; i < DEVICES_MAX; i++) {
        int value = read_number("/sys/class/thermal/thermal_zone%d/temp", i);

        if (value > hottest) {
            hottest = value;
        }
    }
    return hottest < 0 ? -1 : (hottest + 500) / 1000;
}

int board_fan(void)
{
    for (int i = 0; i < DEVICES_MAX; i++) {
        char path[64];
        char name[32] = "";
        FILE *file;

        snprintf(path, sizeof(path), "/sys/class/hwmon/hwmon%d/name", i);
        file = fopen(path, "r");
        if (file == NULL) {
            continue;
        }
        if (fgets(name, sizeof(name), file) != NULL) {
            name[strcspn(name, "\n")] = '\0';
        }
        fclose(file);
        if (strcmp(name, FAN_DRIVER) == 0) {
            return read_number("/sys/class/hwmon/hwmon%d/fan1_input", i);
        }
    }
    return -1;
}
