/*
 * Capture: turns a received frame and its metadata into one station line, as defined
 * in protocol/station-line.md. It never decodes a payload.
 */

#pragma once

#include <stddef.h>

#include "esp_err.h"

#include "radio.h"
#include "station_line.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Read the station EUI from the chip's base MAC. Call once, before capture_line(). */
esp_err_t capture_init(void);

/** The station EUI: sixteen uppercase hex digits. */
const char *capture_station_eui(void);

/**
 * One frame to one station line in `out`, which holds STATION_LINE_MAX_CHARS. The line
 * gets the next sequence number. M2 has no clock: the time is the uptime and the time
 * source is "none".
 */
esp_err_t capture_line(const radio_frame_t *frame, char *out, size_t out_size);

#ifdef __cplusplus
}
#endif
