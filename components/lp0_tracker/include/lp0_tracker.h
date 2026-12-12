/*
 * The LP0 tracker on the device: the protocol logic of lp0_tracker_core.c joined to the
 * radio, with messages of its own to offload. A ThinkNode M5 in this mode is a tracker; with
 * a second one as the station, an offload needs no collar and no RangerEdge.
 *
 * It makes a status message (port 4) at its interval, and at the position interval wakes its
 * GNSS receiver for a new fix and makes a position (port 13) from it. It keeps them in flash
 * as a collar keeps its flash log (tracker_log.h): a message stays there after a station has
 * confirmed it, marked as confirmed, until the log is cleared or its oldest part makes room.
 * It offloads the unconfirmed ones to a station as LoRaWAN frames under its own device address
 * and keys.
 *
 * It exists only in a firmware built with CONFIG_STATION_RADIO_TX_ENABLE. Unlike the station,
 * it transmits without being asked: a DISCOVER at every visit interval while it has messages.
 *
 * Runs on unit A, which offloaded to unit B as a station (docs/hardware/thinknode-m5.md).
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "sdkconfig.h"

#include "radio.h"
#include "tracker_messages.h"

#ifdef __cplusplus
extern "C" {
#endif

#if CONFIG_STATION_RADIO_TX_ENABLE

/** What the tracker is set to. The cluster key and the radio settings are those of `lp0_station`. */
typedef struct {
    bool has_address;
    bool has_network_key;
    bool has_application_key;
    uint8_t address[4];          /**< DevAddr, high byte first; random until the user sets one */
    uint8_t network_key[16];     /**< NwkSKey */
    uint8_t application_key[16]; /**< AppSKey */
    uint8_t eui[8];              /**< the tracker's EUI in a DISCOVER; by default the station EUI of this M5 */
    uint32_t status_seconds;     /**< between status messages; 0 for none */
    uint32_t position_seconds;   /**< between two GNSS fixes, each reported as a position; 0 for none */
    uint32_t visit_seconds;      /**< between two DISCOVERs while messages wait, at least 30 */
} lp0_tracker_settings_t;

/** What is in the tracker's log, and what the tracker has done since the device started. */
typedef struct {
    uint32_t queued;             /**< messages in the log that no station has confirmed */
    uint32_t stored;             /**< messages in the log, confirmed or not */
    uint32_t positions;          /**< of them positions; the others are status messages */
    uint32_t queued_positions;   /**< of the unconfirmed messages, the positions */
    uint32_t newest_seconds;     /**< the Unix time of the newest message in the log; 0 for an empty log */
    uint32_t capacity;           /**< how many the log holds before the oldest make room */
    uint32_t overwritten;        /**< unconfirmed messages that made room for new ones */
    uint32_t discovers;
    uint32_t unanswered;
    uint32_t visits_complete;
    uint32_t visits_partial;
    uint32_t visits_lost;
    uint32_t frames_confirmed;
    uint32_t messages_confirmed;
    uint32_t next_visit_seconds; /**< until it looks for a station again; 0 when it does so now or has nothing to offload */
    const char *last_visit;      /**< how the last visit ended: "complete", "partial" or "lost"; NULL before the first */
    int64_t last_visit_age_seconds; /**< since it ended */
} lp0_tracker_counts_t;

/** How many of its last messages a host can ask for at once. */
#define LP0_TRACKER_LOG     120
/** How many of them a host gets when it does not say. */
#define LP0_TRACKER_REPORTS 20

/** One message the tracker made, as it would go on the air. */
typedef struct {
    uint32_t id;                 /**< counts up with every message; starts again only after a clear and a restart */
    uint8_t port;
    uint8_t message[TRACKER_MESSAGE_BYTES];
    uint32_t unix_seconds;       /**< when it was made */
    bool confirmed;              /**< a station has stored the frame that carried it */
} lp0_tracker_report_t;

/** Read the tracker's settings. `battery_mv` gives the battery voltage for the status message. Call after lp0_station_init(). */
esp_err_t lp0_tracker_init(uint16_t (*battery_mv)(void));

/**
 * True when the device can be a tracker: the cluster key is set, and the flash for its log is
 * free (frame_log_tracker_flash()). The device address and both keys are always there: a
 * device makes its own at its first start.
 */
bool lp0_tracker_provisioned(void);

/** True when the tracker mode was on when the device last stopped: it starts in it again. */
bool lp0_tracker_wanted(void);

void lp0_tracker_get_settings(lp0_tracker_settings_t *settings);

/** Keep new settings. A tracker that is running goes on with them. */
esp_err_t lp0_tracker_set_settings(const lp0_tracker_settings_t *settings);

/** Start the tracker mode. The station mode ends; the two never run together. */
esp_err_t lp0_tracker_begin(void);

/** Leave the tracker mode. A visit in progress is dropped; the log stays. */
void lp0_tracker_end(void);

bool lp0_tracker_active(void);

/** What the tracker is doing, in a word for the screen. */
const char *lp0_tracker_state(void);

void lp0_tracker_get_counts(lp0_tracker_counts_t *counts);

/** The tracker's last messages, the newest first, at most `capacity` of them into `reports`. Returns how many. */
size_t lp0_tracker_reports(lp0_tracker_report_t *reports, size_t capacity);

/**
 * Erase the tracker's log in flash: every message, also those that wait for a station, which
 * are then never offloaded. Refused with ESP_ERR_INVALID_STATE while a visit is going on.
 */
esp_err_t lp0_tracker_clear(void);

/** Make a status message and look for a station at once; take a new fix, and report it when it is there. */
esp_err_t lp0_tracker_send_now(void);

/** Give an event of the radio to the tracker. Call from the task that reads the radio. */
void lp0_tracker_handle(const radio_frame_t *event);

/** The tracker's clock: new messages, the next visit, its deadlines. Call at least every 100 ms while it is active. */
void lp0_tracker_tick(void);

#endif

#ifdef __cplusplus
}
#endif
