/*
 * The station's commands, see protocol/serial.md: what a host, or a person at a terminal,
 * can ask of the station. A transport hands in lines and gets reply lines back; USB serial
 * does so now, BLE later.
 */

#pragma once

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

#ifdef __cplusplus
}
#endif
