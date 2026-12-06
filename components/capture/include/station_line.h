/*
 * The station line: one received frame as one line of JSON, as defined in
 * protocol/station-line.md.
 *
 * This file and station_line.c use the C library only, so the host tests build the same
 * code and give its lines to the parser of Smart Parks Protect.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define STATION_EUI_CHARS 16
/* The longest line: 255 bytes of frame are 340 characters of base64, plus the fields. */
#define STATION_LINE_MAX_CHARS 896
#define STATION_LINE_FRAME_MAX_BYTES 255

typedef struct {
    const char *station_eui;   /**< sixteen uppercase hex digits */
    int64_t unix_seconds;      /**< reception time; the uptime when time_source is "none" */
    const char *time_source;   /**< "gnss", "rtc", "host" or "none" */
    const char *mode;          /**< "lp1" or "lp0" */
    uint32_t sequence;
    uint32_t frequency_hz;
    uint8_t spreading_factor;
    uint16_t bandwidth_khz;
    int16_t rssi_dbm;
    int8_t snr_db;
    const uint8_t *data;
    size_t size;
    /* Where the station was when it received the frame, when it knows. */
    bool has_position;
    int32_t latitude_e7;        /**< degrees times ten million, north positive */
    int32_t longitude_e7;       /**< east positive */
    /* A frame received inside an LP0 session, or carried by an LP0 STATUS frame, also gets
       an `lp0` object. Leave lp0_version at 0 for any other frame. */
    uint8_t lp0_version;        /**< the protocol's own version number; 0 writes no object */
    const char *lp0_source_eui; /**< the tracker, or the station that sent the STATUS: sixteen hex digits */
    uint32_t lp0_session;
    uint16_t lp0_window;
    uint8_t lp0_slot;
} station_line_t;

/**
 * The station EUI from a base MAC address: FF FE goes in the middle of the EUI-48.
 * `eui` gets sixteen uppercase hex digits and a terminating zero.
 */
void station_eui_from_mac(const uint8_t mac[6], char eui[STATION_EUI_CHARS + 1]);

/**
 * Write one line, with its newline and a terminating zero, into `out`.
 * Returns the length without the zero, or -1 when the frame is empty or too long or the
 * line does not fit.
 */
int station_line_format(const station_line_t *line, char *out, size_t out_size);

#ifdef __cplusplus
}
#endif
