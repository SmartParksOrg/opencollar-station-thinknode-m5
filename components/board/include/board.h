/*
 * Board support for the Elecrow ThinkNode M5: pins, I/O expander, power rails and
 * PCB revision detection. Pin numbers live here and nowhere else.
 */

#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Start the component. A stub until M1: it logs and returns ESP_OK.
 */
esp_err_t board_init(void);

#ifdef __cplusplus
}
#endif
