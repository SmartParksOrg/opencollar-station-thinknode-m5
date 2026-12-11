/*
 * E-paper display: GDEY0154D67, 1.54 inch, 200 x 200, controller SSD1681, on an SPI host
 * of its own. It shows a picture with a full refresh or with a fast update.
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

/** How the panel gets a new picture. */
typedef enum {
    /** The whole panel flashes to black and white and then shows the picture: about two seconds, and no trace of what was there. */
    DISPLAY_UPDATE_FULL,
    /** Only the pixels that change move, without a flash: well under a second. After many of these a faint trace of earlier pictures can stay, which a full refresh clears. */
    DISPLAY_UPDATE_FAST,
} display_update_t;

/**
 * Show a picture of 200 x 200 pixels, then put the panel to sleep. `picture` holds 5000 bytes,
 * rows from the top, one bit per pixel, 1 for black. Blocks for the update. The first picture
 * after start is always shown with a full refresh.
 */
esp_err_t display_show(const uint8_t *picture, display_update_t update);

#ifdef __cplusplus
}
#endif
