/*
 * Capture: turns a received frame and its metadata into one station line, as defined
 * in protocol/station-line.md. It never decodes a payload.
 */

#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Start the component. A stub until M2: it logs and returns ESP_OK.
 */
esp_err_t capture_init(void);

#ifdef __cplusplus
}
#endif
