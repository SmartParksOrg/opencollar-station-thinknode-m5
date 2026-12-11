/*
 * The LP0 test tracker on the device: the protocol logic of lp0_tracker_core.c joined to the
 * radio, with messages of its own to offload. A second ThinkNode M5 in this mode stands in
 * for a collar when an LP0 station is tested.
 *
 * It makes a status message (port 4) and a position from its GNSS receiver (port 13) at
 * their intervals, keeps them as a collar keeps its flash log, and offloads them to a
 * station as LoRaWAN frames under its own device address and keys.
 *
 * It exists only in a firmware built with CONFIG_STATION_RADIO_TX_ENABLE. Unlike the station,
 * it transmits without being asked: a DISCOVER at every visit interval while it has messages.
 *
 * Not run on a device yet.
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

/** What the tracker is set to. The cluster key and the radio settings are those of `lp0_station`. */
typedef struct {
    bool has_address;
    bool has_network_key;
    bool has_application_key;
    uint8_t address[4];          /**< DevAddr, high byte first */
    uint8_t network_key[16];     /**< NwkSKey */
    uint8_t application_key[16]; /**< AppSKey */
    uint8_t eui[8];              /**< the tracker's EUI in a DISCOVER; by default the station EUI of this M5 */
    uint32_t status_seconds;     /**< between status messages; 0 for none */
    uint32_t position_seconds;   /**< between position messages; 0 for none */
    uint32_t visit_seconds;      /**< between two DISCOVERs while messages wait, at least 30 */
} lp0_tracker_settings_t;

/** What the tracker has done since it started. */
typedef struct {
    uint32_t queued;             /**< messages waiting for a station */
    uint32_t refused;            /**< messages that found the queue full */
    uint32_t discovers;
    uint32_t unanswered;
    uint32_t visits_complete;
    uint32_t visits_partial;
    uint32_t visits_lost;
    uint32_t frames_confirmed;
    uint32_t messages_confirmed;
} lp0_tracker_counts_t;

/** Read the tracker's settings. `battery_mv` gives the battery voltage for the status message. Call after lp0_station_init(). */
esp_err_t lp0_tracker_init(uint16_t (*battery_mv)(void));

/** True when the device address, both keys and the cluster key are set. */
bool lp0_tracker_provisioned(void);

/** True when the tracker mode was on when the device last stopped: it starts in it again. */
bool lp0_tracker_wanted(void);

void lp0_tracker_get_settings(lp0_tracker_settings_t *settings);

/** Keep new settings. A tracker that is running goes on with them. */
esp_err_t lp0_tracker_set_settings(const lp0_tracker_settings_t *settings);

/** Start the tracker mode. The station mode ends; the two never run together. */
esp_err_t lp0_tracker_begin(void);

/** Leave the tracker mode. A visit in progress is dropped; the messages that wait stay. */
void lp0_tracker_end(void);

bool lp0_tracker_active(void);

/** What the tracker is doing, in a word for the screen. */
const char *lp0_tracker_state(void);

void lp0_tracker_get_counts(lp0_tracker_counts_t *counts);

/** Make a status message and a position now, and look for a station at once. */
esp_err_t lp0_tracker_send_now(void);

/** Give an event of the radio to the tracker. Call from the task that reads the radio. */
void lp0_tracker_handle(const radio_frame_t *event);

/** The tracker's clock: new messages, the next visit, its deadlines. Call at least every 100 ms while it is active. */
void lp0_tracker_tick(void);

#endif

#ifdef __cplusplus
}
#endif
