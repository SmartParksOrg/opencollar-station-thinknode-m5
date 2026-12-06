/*
 * The LP0 station on the device: the protocol logic of lp0_station_core.c joined to the
 * radio, the frame log and the settings. It exists only in a firmware built with
 * CONFIG_STATION_RADIO_TX_ENABLE, because a station must answer a tracker.
 *
 * Not run on a device yet, and not tried against a real tracker.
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

/** What the station is set to. The radio settings are fixed in this firmware. */
typedef struct {
    bool has_key;
    uint8_t key[16];          /**< the cluster master key, when has_key */
    uint8_t id;
    uint8_t count;
    uint32_t discovery_hz;
    uint8_t spreading_factor;
    uint16_t bandwidth_khz;
    int8_t power_dbm;
    bool cycled_listen;       /**< the radio sleeps between listens while waiting for a tracker */
} lp0_station_settings_t;

/**
 * The station's settings, the key included: a host that holds the cable, or has paired over
 * Bluetooth with the code on the screen, may read what it may also write (D68).
 */
void lp0_station_get_settings(lp0_station_settings_t *settings);

/** Start the station mode: listen on the discovery channel and answer trackers. */
esp_err_t lp0_station_begin(void);

/** Leave the station mode. A visit in progress is dropped; what was stored stays. */
void lp0_station_end(void);

bool lp0_station_active(void);

/** What the station is doing, in a few words for the screen. */
const char *lp0_station_state(void);

/** Give an event of the radio to the station. Call from the task that reads the radio. */
void lp0_station_handle(const radio_frame_t *event);

/** Check the station's deadlines. Call at least every 100 ms while it is active. */
void lp0_station_tick(void);

#endif

#ifdef __cplusplus
}
#endif
