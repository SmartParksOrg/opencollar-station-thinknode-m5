/*
 * E-paper display: GDEY0154D67, 1.54 inch, 200 x 200, controller SSD1681, on an SPI host
 * of its own. For now it shows the Smart Parks logo at start; the status screen comes
 * with M5.
 */

#pragma once

#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Set up the display's SPI host and pins. Call after board_init(), once. */
esp_err_t display_init(void);

/**
 * Show the Smart Parks logo with one full refresh, then put the panel to sleep. The image
 * stays without power. Blocks for the refresh, a few seconds: call it from a task that may
 * wait.
 */
esp_err_t display_show_logo(void);

/**
 * Show a picture of 200 x 200 pixels with one full refresh, then put the panel to sleep.
 * `picture` holds 5000 bytes, rows from the top, one bit per pixel, 1 for black. Blocks
 * for the refresh.
 */
esp_err_t display_show(const uint8_t *picture);

#ifdef __cplusplus
}
#endif
