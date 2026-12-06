/*
 * Serial transfer: station lines out over USB serial and a few text commands in, as
 * defined in protocol/serial.md. Later the framed command set.
 */

#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Called with one line from the host. The line may be changed while it is read. */
typedef void (*transfer_serial_command_t)(char *line);

/**
 * Take over the console UART for reading and start the task that reads command lines.
 * `on_command` runs in that task.
 */
esp_err_t transfer_serial_init(transfer_serial_command_t on_command);

/** Write one station line, which ends in a newline, as a whole. Safe from any task. */
esp_err_t transfer_serial_write_line(const char *line);

#ifdef __cplusplus
}
#endif
