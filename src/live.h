/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    live.h
 * @brief   Live picture of one camera or two on the display
 */
#ifndef LIVE_H
#define LIVE_H

#include <signal.h>

#include "options.h"
#include "session.h"

#define LIVE_CAMERAS        2

/*
 * Show the open cameras side by side until 'stopping' is set, and close them.
 * Returns 0, or -1 after printing the error.
 */
int live_run(struct session *sessions, int count,
             const struct options *options,
             const volatile sig_atomic_t *stopping);

#endif
