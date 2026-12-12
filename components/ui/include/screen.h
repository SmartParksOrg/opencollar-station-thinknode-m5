/*
 * What the e-paper shows: the status of the station, drawn into a 200 x 200 picture of
 * one bit per pixel.
 *
 * C library only: the host tests draw the same screen and look at it.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SCREEN_WIDTH      200
#define SCREEN_HEIGHT     200
#define SCREEN_ROW_BYTES  (SCREEN_WIDTH / 8)
#define SCREEN_BYTES      (SCREEN_ROW_BYTES * SCREEN_HEIGHT)

/* The font: 95 characters from the space on, 10 x 18 pixels each, 19 to a row, as one bit
   per pixel with 1 for black. */
#define SCREEN_FONT_WIDTH     10
#define SCREEN_FONT_HEIGHT    18
#define SCREEN_FONT_PER_ROW   19
#define SCREEN_FONT_ROW_BYTES 24
#define SCREEN_FONT_BYTES     (SCREEN_FONT_ROW_BYTES * 5 * SCREEN_FONT_HEIGHT)
#define SCREEN_COLUMNS        (SCREEN_WIDTH / SCREEN_FONT_WIDTH)
#define SCREEN_ROWS           (SCREEN_HEIGHT / SCREEN_FONT_HEIGHT)

typedef struct {
    const char *mode;         /**< "LP1 monitor", "LP0 listen", "LP0 station" or "LP0 tracker" */
    const char *state;        /**< what the station is doing, a few words */
    uint32_t stored;          /**< frames in flash */
    bool log_full;
    uint32_t heard;           /**< frames received since start */
    bool has_last;            /**< a frame was heard: the three fields below count */
    uint32_t last_address;    /**< DevAddr of the last LoRaWAN frame, or of the tracker in a visit */
    int16_t rssi_dbm;
    int8_t snr_db;
    const char *gnss;         /**< a few words on the GNSS receiver: "fix 8 sat", "searching", "no receiver" */
    uint16_t battery_mv;      /**< 0 when not measured */
    bool usb_power;
    int64_t unix_seconds;
    const char *time_source;  /**< "none", "host", "rtc" or "gnss" */
    const char *eui;          /**< sixteen hex digits */
    const char *version;
    bool may_transmit;        /**< the LP0 station variant */
    bool bluetooth;           /**< Bluetooth is switched on */
} screen_status_t;

/**
 * Draw the status screen. `font` is the font picture without its file header;
 * `picture` gets SCREEN_BYTES, rows from the top, 1 for black.
 */
void screen_draw_status(const screen_status_t *status, const uint8_t *font, uint8_t *picture);

/** The most digits screen_draw_code() has room for at its size. */
#define SCREEN_CODE_DIGITS_MAX 5

/**
 * Draw the screen with the code a Bluetooth host must give: the digits four times as large as
 * other text, so they are read at arm's length. `digits` is a text of digits.
 */
void screen_draw_code(const char *digits, const uint8_t *font, uint8_t *picture);

/**
 * Draw a page of the menu: its title, its lines from the third row on with the one under the
 * cursor white on black, and on the last row what the two buttons do.
 */
void screen_draw_menu(const char *title, const char *const *lines, int count, int cursor, const uint8_t *font,
                      uint8_t *picture);

/* The logo of the About screen: a quarter of the screen, as one bit per pixel with 1 for black, rows padded to whole bytes. */
#define SCREEN_LOGO_WIDTH     100
#define SCREEN_LOGO_HEIGHT    100
#define SCREEN_LOGO_ROW_BYTES ((SCREEN_LOGO_WIDTH + 7) / 8)
#define SCREEN_LOGO_BYTES     (SCREEN_LOGO_ROW_BYTES * SCREEN_LOGO_HEIGHT)

/**
 * Draw the About screen: the Smart Parks logo at the top in the middle, as it is in `logo`,
 * then the station's name, its firmware version and where Smart Parks is found.
 */
void screen_draw_about(const uint8_t *logo, const char *version, const uint8_t *font, uint8_t *picture);

/** What the offload screen shows: for a tracker what waits, for a station what it holds. */
typedef struct {
    bool tracker;             /**< an LP0 tracker; false for an LP0 station */
    uint32_t number;          /**< drawn large: messages waiting for a station, or frames stored for a host */
    bool has_last;            /**< there has been a visit since start: `last_end` and `last_age_seconds` count */
    const char *last_end;     /**< how the last visit ended, or "running": one word */
    int64_t last_age_seconds; /**< since the last visit ended, or since its last frame */
    /* A tracker. */
    uint32_t confirmed;       /**< messages a station has confirmed since start */
    uint32_t next_seconds;    /**< until it looks for a station again; 0 when it does so now or nothing waits */
    /* A station. */
    uint32_t last_frames;     /**< frames stored in the last visit */
    uint32_t last_address;    /**< DevAddr of the tracker of the last visit */
    uint32_t visits;          /**< visits since start */
} screen_offload_t;

/**
 * Draw the offload screen: the number that matters four times as large as other text, and
 * below it the last visit. Times are those of the moment it is drawn.
 */
void screen_draw_offload(const screen_offload_t *offload, const uint8_t *font, uint8_t *picture);

/** What the log screen shows: what is in flash, for a tracker its own reports, for a station the frames it stored. */
typedef struct {
    bool tracker;             /**< an LP0 tracker; false for an LP0 station */
    uint32_t number;          /**< drawn large: reports or frames in flash */
    uint32_t full_percent;    /**< how full the log is */
    bool has_newest;          /**< `newest_age_seconds` counts */
    int64_t newest_age_seconds; /**< since the newest report was made or the newest frame received */
    /* A tracker. */
    uint32_t status;          /**< status reports in the log */
    uint32_t status_confirmed; /**< of them, those a station has confirmed; shown as a percentage */
    uint32_t positions;       /**< positions in the log */
    uint32_t positions_confirmed;
    uint32_t waiting;         /**< reports no station has confirmed yet */
    /* A station. */
    uint32_t trackers;        /**< different trackers among the stored frames */
    bool more_trackers;       /**< more of them than the station tells apart */
    uint32_t not_taken;       /**< frames no host has confirmed to have */
} screen_log_t;

/**
 * Draw the log screen: the number of reports or frames in flash three times as large as
 * other text, and below it what they are. Each kind of a tracker's reports shows which
 * percentage of it a station confirmed. Times are those of the moment it is drawn.
 */
void screen_draw_log(const screen_log_t *log, const uint8_t *font, uint8_t *picture);

/** What the identity screen shows: which device this is. */
typedef struct {
    const char *mode;         /**< "LP1 monitor", "LP0 listen", "LP0 station" or "LP0 tracker", for the title */
    bool tracker;             /**< an LP0 tracker is known by its device address; every other mode by the station EUI */
    uint32_t address;         /**< the tracker's DevAddr */
    const char *eui;          /**< sixteen hex digits: the station EUI, or the EUI a tracker gives in a DISCOVER */
    const char *version;
} screen_identity_t;

/**
 * Draw the identity screen: the tracker's device address, or the station EUI in two halves,
 * twice as large as other text. A station is known to Protect by its EUI, as a gateway is.
 */
void screen_draw_identity(const screen_identity_t *identity, const uint8_t *font, uint8_t *picture);

/** What the GNSS screen shows. */
typedef struct {
    const char *state;        /**< in a person's words: "searching", "fix", "asleep", "no fix found", "switched off" */
    uint8_t satellites;       /**< used in the fix, by the receiver's last report */
    uint16_t accuracy_m;      /**< 0 when not known */
    bool has_position;        /**< there has been a fix since start: the three fields below count */
    int32_t latitude_e7;
    int32_t longitude_e7;
    int64_t fix_age_seconds;
    int64_t unix_seconds;
    const char *time_source;  /**< "none", "host", "rtc" or "gnss" */
    bool always_on;           /**< the receiver does not sleep after a fix */
    bool has_search;          /**< a search has ended in a fix since start: the two fields below count */
    uint32_t search_seconds;  /**< how long the last such search took */
    bool search_hot;          /**< it was for a hot fix */
} screen_gnss_t;

/** Draw the GNSS screen: how the receiver is doing, where the station is and since when. */
void screen_draw_gnss(const screen_gnss_t *gnss, const uint8_t *font, uint8_t *picture);

#ifdef __cplusplus
}
#endif
