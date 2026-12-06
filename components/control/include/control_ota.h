/*
 * Firmware update over the command protocol, see control_ota.c.
 */

#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Carry out "ota <arguments>". Returns the reply text, which may be `reply` itself. */
const char *control_ota_command(const char *arguments, char *reply, size_t reply_size);

/**
 * Call when the station has started well. A firmware that was just installed is then kept;
 * one that never gets here is replaced by the previous one at the next start.
 */
void control_ota_confirm_running_firmware(void);

#ifdef __cplusplus
}
#endif
