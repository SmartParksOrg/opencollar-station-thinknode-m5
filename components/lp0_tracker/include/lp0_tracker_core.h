/*
 * The LP0 test tracker: what a tracker does from its DISCOVER to the station's FINISH_ACK.
 *
 * It exists to test an LP0 station without a collar or a RangerEdge: a second ThinkNode M5
 * plays the tracker. This is this repository's own logic, written after the tracker mode
 * of the collar firmware (smartparks-opencollar-edge-fw at 891dc4a, app/src/lp0/lp0.c), so
 * that a station sees what a tracker would send. Wire formats, keys and timing come from
 * third_party/lp0_core, which is the firmware's own code.
 *
 * It is plain C and touches nothing itself. The radio, the random numbers, the counter and
 * the frames to offload come in through lp0_tracker_port_t, so the host tests run whole
 * visits against the station logic of this repository.
 *
 * Left out, compared with the firmware's tracker: the radio asleep between its turns, the
 * quiet-channel scan after the switch and the RSSI gates, the command window on port 34
 * after each window, and resuming an interrupted offload.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lp0_codec.h"
#include "lp0_handover.h"
#include "lp0_station_core.h"

#ifdef __cplusplus
extern "C" {
#endif

/** What the tracker needs from its platform. */
typedef struct {
    void *context;
    /** Receive without end on this setting. Replaces what the radio was doing. */
    void (*listen)(void *context, const lp0_station_phy_t *phy);
    /** Send the frame at `at_ms` on the clock of the events, then report with lp0_tracker_on_tx_done(). */
    void (*transmit)(void *context, const lp0_station_phy_t *phy, const uint8_t *frame, size_t length, int64_t at_ms);
    void (*random)(void *context, uint8_t *bytes, size_t length);
    /** The next transmit counter, never used twice, also after a restart. */
    bool (*next_counter)(void *context, uint16_t *counter);
    /**
     * The next window to offload: up to LP0_CODEC_WINDOW_MAX complete inner frames, each a
     * LoRaWAN uplink under the tracker's own keys. Returns the number of frames, 0 when
     * nothing is left.
     */
    uint8_t (*window)(void *context, uint8_t frames[LP0_CODEC_WINDOW_MAX][LP0_CODEC_INNER_MAX],
                      uint8_t lengths[LP0_CODEC_WINDOW_MAX]);
    /** The window is settled: bit n of `saved` is set when the station stored frame n. */
    void (*settled)(void *context, uint8_t slots, uint8_t saved);
} lp0_tracker_port_t;

typedef enum {
    LP0_TRACKER_IDLE,        /**< between visits */
    LP0_TRACKER_DISCOVER_TX,
    LP0_TRACKER_OFFER_RX,    /**< collecting OFFERs for the response window */
    LP0_TRACKER_SELECT_TX,
    LP0_TRACKER_ACCEPT_RX,
    LP0_TRACKER_SWITCH_WAIT, /**< ACCEPT received, waiting to change to the offload channel */
    LP0_TRACKER_PROBE_WAIT,
    LP0_TRACKER_PROBE_TX,
    LP0_TRACKER_READY_RX,
    LP0_TRACKER_DATA_WAIT,   /**< the pause between two DATA frames */
    LP0_TRACKER_DATA_TX,
    LP0_TRACKER_RECEIPT_RX,
    LP0_TRACKER_REQUEST_TX,  /**< asking again for a receipt that did not come */
    LP0_TRACKER_FINISH_WAIT,
    LP0_TRACKER_FINISH_TX,
    LP0_TRACKER_FINISH_RX,
} lp0_tracker_phase_t;

typedef struct {
    uint32_t discovers;        /**< DISCOVERs sent */
    uint32_t unanswered;       /**< DISCOVERs no station offered to */
    uint32_t visits_opened;    /**< ACCEPTs taken */
    uint32_t visits_complete;  /**< FINISH acknowledged, everything confirmed */
    uint32_t visits_partial;   /**< FINISH acknowledged, something left */
    uint32_t visits_lost;      /**< ended by a deadline or a refusal */
    uint32_t frames_sent;      /**< inner frames sent, resends not counted */
    uint32_t frames_confirmed; /**< inner frames a station confirmed as stored */
    uint32_t rejected;         /**< received frames that were not admitted */
} lp0_tracker_counters_t;

typedef struct {
    lp0_tracker_port_t port;
    struct lp0_settings_snapshot settings;
    struct lp0_handover_policy policy;
    struct lp0_communication_params params; /**< discovery PHY, for airtimes */
    uint32_t max_airtime_ms;
    lp0_tracker_phase_t phase;
    lp0_tracker_counters_t counters;

    /* One discovery attempt. */
    struct lp0_link_key auth;            /**< cluster key with the tracker's own address */
    struct lp0_codec_discovery discover;
    struct lp0_codec_discovery candidate; /**< the best OFFER so far */
    int16_t candidate_rssi_dbm;
    bool has_candidate;
    struct lp0_codec_discovery selection;
    struct lp0_codec_discovery acceptance;
    uint16_t offer_counter;
    int64_t window_end_ms;               /**< of the receive window of the current phase */
    int64_t discovery_until_ms;
    struct lp0_selection_timing accept_timing;

    /* One session. */
    struct lp0_codec_session session;
    bool in_session;
    bool linked;                         /**< LINK_READY received */
    int64_t switch_at_ms;
    int64_t probe_at_ms;
    int64_t link_until_ms;
    int64_t progress_until_ms;
    int64_t ready_at_ms;
    uint8_t probes;
    uint16_t window;
    uint8_t slots;
    uint8_t turn;                        /**< frames of the window still to send in this round */
    uint8_t saved;
    uint8_t repairs;
    uint8_t receipt_requests;
    uint8_t slot;
    uint8_t fragment;
    bool receipt_wanted;                 /**< this DATA frame asks for the receipt */
    int64_t next_data_ms;
    uint8_t frames[LP0_CODEC_WINDOW_MAX][LP0_CODEC_INNER_MAX];
    uint8_t lengths[LP0_CODEC_WINDOW_MAX];
    struct lp0_codec_frame_ref sent;     /**< the last DATA frame, for its receipt */
    uint8_t completion;
    uint8_t attempts;
    int64_t tx_started_ms;
} lp0_tracker_t;

/**
 * Check the settings and wait for lp0_tracker_visit(). `settings->node[0]` must be 1
 * (tracker), `link.address` the tracker's device address, and the EUI not zero. In these
 * settings `tx_hz` is where the tracker sends and `rx_hz` where it hears a station.
 * Returns 0, or a negative errno value from the checks of the LP0 core.
 */
int lp0_tracker_start(lp0_tracker_t *tracker, const struct lp0_settings_snapshot *settings,
                      const lp0_tracker_port_t *port, int64_t now_ms);

/** Look for a station now. Returns false while a visit is going on, or when the DISCOVER cannot be built. */
bool lp0_tracker_visit(lp0_tracker_t *tracker, int64_t now_ms);

/** A frame the radio received with a correct CRC, with the time its reception ended. */
void lp0_tracker_on_frame(lp0_tracker_t *tracker, const uint8_t *raw, size_t length, int64_t received_ms,
                          int16_t rssi_dbm);

/** The transmission asked for with `transmit` has ended. */
void lp0_tracker_on_tx_done(lp0_tracker_t *tracker, int64_t done_ms);

/** The transmission asked for with `transmit` was not sent. The attempt or the visit ends. */
void lp0_tracker_on_tx_failed(lp0_tracker_t *tracker);

/** Call often, at least every 100 ms: the tracker's turns and deadlines are checked here. */
void lp0_tracker_on_tick(lp0_tracker_t *tracker, int64_t now_ms);

#ifdef __cplusplus
}
#endif
