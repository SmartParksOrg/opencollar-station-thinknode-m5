/*
 * Serial transfer: station lines out over USB serial, as defined in
 * protocol/serial.md. Later the framed command set.
 */

#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Start the component. A stub until M2: it logs and returns ESP_OK.
 */
esp_err_t transfer_serial_init(void);

#ifdef __cplusplus
}
#endif
