/*
 * The LP0 offload station: what a station does from a tracker's DISCOVER to its FINISH.
 *
 * This is the station's own logic, written for this repository after the station mode of
 * the collar firmware (smartparks-opencollar-edge-fw at 891dc4a, app/src/lp0/lp0.c), so
 * that a tracker cannot tell the two apart on the air. Wire formats, keys and timing come
 * from third_party/lp0_core, which is the firmware's own code.
 *
 * It is plain C and touches nothing itself. The radio, the clock, the flash and the
 * random numbers come in through lp0_station_port_t, so the host tests run a whole visit
 * against a simulated tracker.
 *
 * Left out, compared with the firmware's station: listening by CAD with the radio asleep in
 * between (this station listens all the time), the quiet-channel scan before ACCEPT and
 * after the switch, the RSSI gates, the command window on port 34, and sending STATUS
 * frames of its own.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lp0_codec.h"
#include "lp0_handover.h"

#ifdef __cplusplus
extern "C" {
#endif

/** How the radio is set for one reception or one transmission. */
typedef struct {
    uint32_t frequency_hz;
    uint8_t spreading_factor;
    uint16_t bandwidth_khz;
    uint8_t coding_rate;      /**< 1 to 4 for 4/5 to 4/8 */
    uint16_t preamble_symbols;
    bool iq_inverted;         /**< a station receives standard and transmits inverted */
} lp0_station_phy_t;

/** One inner frame to keep: a LoRaWAN uplink under the tracker's own keys, never opened. */
typedef struct {
    const uint8_t *inner;
    size_t length;
    uint8_t source_eui[8];    /**< the tracker, or the station that sent a STATUS */
    uint32_t session_id;      /**< 0 for a STATUS frame */
    uint16_t window;
    uint8_t slot;
    int16_t rssi_dbm;         /**< of the radio frame that completed it */
    int8_t snr_db;
    int64_t received_ms;
    lp0_station_phy_t phy;
} lp0_station_frame_t;

/** What the station needs from its platform. */
typedef struct {
    void *context;
    /** Receive without end on this setting. Replaces what the radio was doing. */
    void (*listen)(void *context, const lp0_station_phy_t *phy);
    /**
     * Send the frame at `at_ms` on the clock of the events, then report with
     * lp0_station_on_tx_done(). The radio stops receiving for it.
     */
    void (*transmit)(void *context, const lp0_station_phy_t *phy, const uint8_t *frame, size_t length, int64_t at_ms);
    /** Keep the frame. True only when it is safely stored; a receipt depends on it. */
    bool (*store)(void *context, const lp0_station_frame_t *frame);
    /** True when the storage can take a whole visit's next frame. */
    bool (*storage_ready)(void *context);
    void (*random)(void *context, uint8_t *bytes, size_t length);
    /** The next transmit counter, reserved so that it is never used twice, also after a restart. */
    bool (*next_counter)(void *context, uint16_t *counter);
} lp0_station_port_t;

typedef enum {
    LP0_STATION_LISTENING,     /**< on the discovery channel, waiting for a DISCOVER */
    LP0_STATION_OFFER_TX,      /**< OFFER handed to the radio for its slot */
    LP0_STATION_PENDING,       /**< waiting for the tracker's SELECT */
    LP0_STATION_ACCEPT_TX,
    LP0_STATION_SWITCH_WAIT,   /**< ACCEPT sent, waiting to change to the offload channel */
    LP0_STATION_LINK,          /**< on the offload channel, waiting for LINK_PROBE */
    LP0_STATION_READY_TX,
    LP0_STATION_RECEIVING,     /**< DATA windows */
    LP0_STATION_RECEIPT_TX,
    LP0_STATION_FINISH_ACK_TX,
    LP0_STATION_TERMINAL,      /**< FINISH acknowledged; repeats are acknowledged again */
} lp0_station_phase_t;

typedef struct {
    uint32_t visits_opened;   /**< sessions accepted */
    uint32_t visits_finished; /**< FINISH acknowledged */
    uint32_t visits_lost;     /**< ended by a deadline */
    uint32_t frames_saved;
    uint32_t frames_not_saved; /**< complete frames the storage did not take */
    uint32_t rejected;        /**< received frames that were not admitted */
} lp0_station_counters_t;

typedef struct {
    lp0_station_port_t port;
    struct lp0_settings_snapshot settings;
    struct lp0_handover_policy policy;
    struct lp0_communication_params params; /**< discovery PHY, for airtimes */
    uint32_t max_airtime_ms;
    lp0_station_phase_t phase;
    lp0_station_counters_t counters;

    /* One discovery attempt. */
    struct lp0_link_key auth;            /**< cluster key with the tracker's address */
    struct lp0_codec_discovery offer;
    struct lp0_codec_discovery selection;
    struct lp0_codec_discovery acceptance;
    uint8_t nonce[16];
    uint16_t offer_counter;
    uint16_t discover_counter;
    uint32_t last_session_id;
    int64_t discovery_until_ms;
    int64_t accept_at_ms;

    /* One session. */
    struct lp0_codec_session session;
    struct lp0_codec_reassembly reassembly;
    lp0_station_phy_t offload_phy;
    int64_t switch_at_ms;
    int64_t probe_at_ms;
    int64_t link_until_ms;
    int64_t inactive_at_ms;
    int64_t terminal_until_ms;
    bool ready_sent;
    uint16_t window;
    uint8_t slots;
    uint8_t received_slots;
    uint8_t saved_slots;
    uint8_t identities[LP0_CODEC_WINDOW_MAX][16];
    bool receipt_requested;
    bool storage_stop;
    bool finished;
    uint8_t completion;
    int64_t tx_started_ms;
} lp0_station_t;

/**
 * Check the settings and start listening. `settings->node[0]` must be 2 (station), the
 * station id `node[1]` below the station count `node[2]`, and the EUI not zero.
 * Returns 0, or a negative errno value from the checks of the LP0 core.
 */
int lp0_station_start(lp0_station_t *station, const struct lp0_settings_snapshot *settings,
                      const lp0_station_port_t *port, int64_t now_ms);

/**
 * How a station may sleep while it waits for a DISCOVER, which a tracker sends with a long
 * wake preamble. Gives a listening and a sleeping time such that every such preamble is
 * heard: one cycle is shorter than the preamble, and after hearing it the radio stays awake
 * (twice the listening time plus the sleeping time) until the frame's header.
 * Returns false when this PHY leaves no room for it; the station then listens without end.
 */
bool lp0_station_listen_cycle(const lp0_station_t *station, uint16_t *listen_ms, uint16_t *sleep_ms);

/** A frame the radio received with a correct CRC, with the time its reception ended. */
void lp0_station_on_frame(lp0_station_t *station, const uint8_t *raw, size_t length, int64_t received_ms,
                          int16_t rssi_dbm, int8_t snr_db);

/** The transmission asked for with `transmit` has ended. */
void lp0_station_on_tx_done(lp0_station_t *station, int64_t done_ms);

/** Call often, at least every 100 ms: the station's deadlines are checked here. */
void lp0_station_on_tick(lp0_station_t *station, int64_t now_ms);

#ifdef __cplusplus
}
#endif
