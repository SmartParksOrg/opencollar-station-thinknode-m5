/*
 * The LP0 station on the device: the protocol logic of lp0_station_core.c joined to the
 * radio, the frame log and the settings. It exists only in a firmware built with
 * CONFIG_STATION_RADIO_TX_ENABLE, because a station must answer a tracker.
 *
 * Runs on unit B, which took the offloads of unit A as a tracker (docs/hardware/thinknode-m5.md).
 * Not tried against a real tracker.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "sdkconfig.h"

#include "radio.h"

#ifdef __cplusplus
extern "C" {
#endif

#if CONFIG_STATION_RADIO_TX_ENABLE

/** Called with every station line that was stored, to show it to a host as well. */
typedef void (*lp0_station_stored_t)(const char *line);

/** Read the station's settings and its transmit counter. Call after frame_log_init(). */
esp_err_t lp0_station_init(lp0_station_stored_t on_stored);

/** True when the cluster master key and the station's place in the cluster are set. */
bool lp0_station_provisioned(void);

/** Keep the cluster master key. It is never written to the log. */
esp_err_t lp0_station_set_key(const uint8_t key[16]);

/** This station's id and the number of stations in the cluster; the id is below the count. */
esp_err_t lp0_station_set_place(uint8_t id, uint8_t count);

/**
 * The radio side of an LP0 cluster. Every tracker and station of a cluster holds the same
 * values, except the power, which is each device's own. The defaults are those of the collar
 * firmware.
 */
typedef struct {
    uint8_t region;           /**< the Semtech modem's region number; 1 is EU868 */
    bool region_bounds;       /**< offload channels inside the region's band; false: 863 to 923 MHz */
    uint32_t listen_hz;       /**< where the station hears a DISCOVER: the trackers' transmit frequency */
    uint32_t answer_hz;       /**< where the station answers: the trackers' receive frequency */
    uint8_t spreading_factor; /**< 5 to 12 */
    uint16_t bandwidth_khz;   /**< 125, 250 or 500 */
    uint8_t coding_rate;      /**< 1 to 4 for 4/5 to 4/8 */
    int8_t power_dbm;         /**< -9 to 22 */
} lp0_station_radio_t;

/** What the station is set to. */
typedef struct {
    bool has_key;
    uint8_t key[16];          /**< the cluster master key, when has_key */
    uint8_t id;
    uint8_t count;
    lp0_station_radio_t radio;
    bool cycled_listen;       /**< the radio sleeps between listens while waiting for a tracker */
} lp0_station_settings_t;

/**
 * The station's settings, the key included: a host that holds the cable, or has paired over
 * Bluetooth with the code on the screen, may read what it may also write (D68).
 */
void lp0_station_get_settings(lp0_station_settings_t *settings);

/**
 * Keep new radio settings. They are checked as a whole first, with the channel plan and the
 * timing of the LP0 core: a combination the protocol cannot use is refused and nothing
 * changes. A station in station mode starts again with the new settings.
 */
esp_err_t lp0_station_set_radio(const lp0_station_radio_t *radio);

/** Start the station mode: listen on the discovery channel and answer trackers. */
esp_err_t lp0_station_begin(void);

/** Leave the station mode. A visit in progress is dropped; what was stored stays. */
void lp0_station_end(void);

bool lp0_station_active(void);

/** What the station is doing, in a few words for the screen. */
const char *lp0_station_state(void);

/** What the station took in visits since it started, for the offload screen. */
typedef struct {
    uint32_t visits;          /**< sessions opened */
    bool has_last;            /**< a visit has stored a frame: the fields below count */
    uint32_t last_frames;     /**< frames stored in the last such visit */
    uint32_t last_address;    /**< DevAddr of its tracker, from the header of the frames */
    int64_t last_age_seconds; /**< since its last frame was stored */
    const char *last_end;     /**< "complete", "lost", or "running" while it goes on */
} lp0_station_offload_t;

void lp0_station_get_offload(lp0_station_offload_t *offload);

/** What the stored frames are, for the log screen. Read from the frame log, so a restart keeps it. */
typedef struct {
    uint32_t trackers;        /**< different trackers among the stored frames */
    bool more_trackers;       /**< more of them than the station tells apart */
    bool has_newest;
    int64_t newest_seconds;   /**< the time of the newest stored frame */
} lp0_station_log_t;

void lp0_station_get_log(lp0_station_log_t *log);

/** Give an event of the radio to the station. Call from the task that reads the radio. */
void lp0_station_handle(const radio_frame_t *event);

/** Check the station's deadlines. Call at least every 100 ms while it is active. */
void lp0_station_tick(void);

#endif

#ifdef __cplusplus
}
#endif
