/*
 * The station's commands, see protocol/serial.md: what a host, or a person at a terminal,
 * can ask of the station. A transport hands in lines and gets reply lines back: USB serial
 * and Bluetooth.
 */

#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Called with each reply line, which ends in a newline. */
typedef void (*control_reply_t)(const char *line, void *arg);

/**
 * Carry out one received line and reply through `reply`. `line` is changed while it is
 * read. One caller at a time.
 */
void control_handle_line(char *line, control_reply_t reply, void *arg);

/**
 * A line from a host that has not proven itself yet: only "code <digits>" is taken, and
 * answered with "ok" when `try_code` accepts the digits, else with "err wrong_code". Any
 * other command is answered with "err locked".
 */
void control_handle_locked_line(char *line, control_reply_t reply, void *arg, bool (*try_code)(const char *digits));

#ifdef __cplusplus
}
#endif
