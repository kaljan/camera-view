/* SPDX-License-Identifier: GPL-2.0-only */
/* With an exception for the TI vision_apps library, see LICENSE.exception */
/**
 * @file    message.h
 * @brief   Errors for the user, as text
 */
#ifndef MESSAGE_H
#define MESSAGE_H

/* One message on stderr */
__attribute__((format(printf, 1, 2)))
void message_error(const char *format, ...);

/* The same with ": " and the reason in errno, which does not change */
__attribute__((format(printf, 1, 2)))
void message_errno(const char *format, ...);

#endif
