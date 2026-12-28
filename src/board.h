/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    board.h
 * @brief   Load, temperature and fan of the board
 */
#ifndef BOARD_H
#define BOARD_H

/* Work of the processor since the start of the board */
struct board_load {
    unsigned long long busy;
    unsigned long long all;
};

/* The load of all cores in percent since the last call, or -1 */
double board_load(struct board_load *last);

/* The hottest sensor in degrees Celsius, or -1 */
int board_temperature(void);

/* In turns per minute, or -1 */
int board_fan(void);

#endif
