/*
 * The LP0 offload station, see lp0_station_core.h. Plain C.
 */

#include "lp0_station_core.h"

#include <errno.h>
#include <string.h>

#include "lp0_profile.h"
#include "lp0_timing.h"

#define HEADER_BYTES        8u    /* 42 69, address reversed, port, body length */
#define KIND_OFFSET         4u    /* in a discovery body: "LP0", version, kind */
#define SESSION_KIND_OFFSET 12u   /* in a session frame */
#define COUNTER_WINDOW      4097u /* how far a peer's counter may run ahead */
#define SERVICE_DELAY_MS    20    /* between deciding to answer and the answer on air */
#define STATISTICS_FPORT    23u   /* FPort of the inner frame of a STATUS */

/* Allowances of the firmware's station (lp0.c at 891dc4a), in milliseconds. A tracker counts
   on a station that stays this long; they are generous because its station writes to an SD
   card. */
#define SAVE_ALLOWANCE_MS(airtime)    (11000u * 3u + 2u * (airtime) + 2500u + 100u + 100u)
#define CONTROL_WINDOW_MS(airtime)    (30000u + 4u * (airtime))
#define INACTIVITY_ALLOWANCE_MS(airtime) \
    (SAVE_ALLOWANCE_MS(airtime) + 10u * ((airtime) + 1750u) + 60000u + CONTROL_WINDOW_MS(airtime) + 30000u + 5000u + \
     2u * (airtime) + 2000u)
#define TERMINAL_ALLOWANCE_MS(airtime) (3u * (5000u + 2u * (airtime) + 2u * CONFIG_LP0_RX_SETUP_MARGIN_MS))
#define TX_WATCHDOG_MS                10000

/* ---- radio settings ---- */

static uint16_t bandwidth_khz_of_code(uint8_t code)
{
    return (uint16_t)(lr11xx_radio_get_lora_bw_in_hz((lr11xx_radio_lora_bw_t)code) / 1000u);
}

/* The discovery channel: the station hears on rx_hz and answers on tx_hz. */
static lp0_station_phy_t discovery_phy(const lp0_station_t *station, bool transmit)
{
    return (lp0_station_phy_t){
        .frequency_hz = transmit ? station->settings.tx_hz : station->settings.rx_hz,
        .spreading_factor = station->settings.radio[0],
        .bandwidth_khz = bandwidth_khz_of_code(station->settings.radio[1]),
        .coding_rate = station->settings.radio[2],
        .preamble_symbols = 8,
        .iq_inverted = transmit,
    };
}

static lp0_station_phy_t profile_phy(const struct lp0_codec_profile *profile, bool transmit)
{
    return (lp0_station_phy_t){
        .frequency_hz = profile->frequency_hz,
        .spreading_factor = profile->spreading_factor,
        .bandwidth_khz = (uint16_t)(125u << profile->bandwidth),
        .coding_rate = profile->coding_rate,
        .preamble_symbols = profile->preamble_symbols,
        .iq_inverted = transmit,
    };
}

static int airtime_ms(const lp0_station_t *station, size_t frame_bytes, uint32_t *ms)
{
    return lp0_airtime_ms(&station->params, false, frame_bytes, ms);
}

bool lp0_station_listen_cycle(const lp0_station_t *station, uint16_t *listen_ms, uint16_t *sleep_ms)
{
    /* What the radio needs to wake, start its oscillator and see a preamble, in milliseconds
       and in symbols. Assumed, until measured on a device. */
    enum { WAKE_UP_MS = 15, DETECT_SYMBOLS = 8, SLEEP_SHORTER_BY_MS = 40 };
    uint16_t symbols = 0;
    if (lp0_wake_preamble_symbols(&station->params, &symbols) != 0) {
        return false;
    }
    const uint32_t bandwidth_hz = (uint32_t)bandwidth_khz_of_code(station->settings.radio[1]) * 1000u;
    const uint32_t symbol_us = (uint32_t)(((uint64_t)1000000 << station->settings.radio[0]) / bandwidth_hz);
    const uint32_t preamble_ms = (uint32_t)symbols * symbol_us / 1000u;
    const uint32_t detect_ms = DETECT_SYMBOLS * symbol_us / 1000u + 1u;
    if (CONFIG_LP0_CAD_SLEEP_MS <= SLEEP_SHORTER_BY_MS || preamble_ms <= CONFIG_LP0_CAD_SLEEP_MS) {
        return false;
    }
    /* Sleep a little less than the tracker allows for, and listen long enough that the
       radio's own stay-awake time reaches the end of the longest preamble. */
    const uint32_t sleep = CONFIG_LP0_CAD_SLEEP_MS - SLEEP_SHORTER_BY_MS;
    const uint32_t listen = (preamble_ms - sleep + 1u) / 2u + 1u;
    if (listen < detect_ms || 2u * listen + sleep < preamble_ms ||
        listen + sleep + WAKE_UP_MS + detect_ms > preamble_ms) {
        return false;
    }
    *listen_ms = (uint16_t)listen;
    *sleep_ms = (uint16_t)sleep;
    return true;
}

/* ---- going back to the discovery channel ---- */

static void listen_for_discover(lp0_station_t *station)
{
    memset(&station->session, 0, sizeof(station->session));
    memset(&station->reassembly, 0, sizeof(station->reassembly));
    memset(&station->offer, 0, sizeof(station->offer));
    memset(&station->selection, 0, sizeof(station->selection));
    memset(&station->acceptance, 0, sizeof(station->acceptance));
    station->ready_sent = false;
    station->window = 0;
    station->slots = 0;
    station->received_slots = 0;
    station->saved_slots = 0;
    station->receipt_requested = false;
    station->storage_stop = false;
    station->finished = false;
    /* A fresh challenge and a reserved counter for the next OFFER. */
    station->port.random(station->port.context, station->nonce, sizeof(station->nonce));
    station->phase = LP0_STATION_LISTENING;
    const lp0_station_phy_t phy = discovery_phy(station, false);
    station->port.listen(station->port.context, &phy);
}

static void listen_on_offload_channel(lp0_station_t *station)
{
    const lp0_station_phy_t phy = profile_phy(&station->acceptance.profile, false);
    station->port.listen(station->port.context, &phy);
}

/* ---- sending ---- */

static void put_header(uint8_t *out, const uint8_t address[4], uint8_t port, size_t body_bytes)
{
    out[0] = LP0_CUSTOM_HEADER_SYNC_BYTES >> 8;
    out[1] = LP0_CUSTOM_HEADER_SYNC_BYTES & 0xFF;
    for (size_t i = 0; i < 4; i++) {
        out[2 + i] = address[3 - i];
    }
    out[6] = port;
    out[7] = (uint8_t)body_bytes;
}

/* OFFER or ACCEPT on the discovery channel. */
static int send_discovery(lp0_station_t *station, const struct lp0_codec_discovery *message, int64_t at_ms,
                          lp0_station_phase_t phase)
{
    uint8_t frame[HEADER_BYTES + LP0_CODEC_ACCEPT_SIZE + 16];
    size_t body_bytes = 0;
    const int err = lp0_codec_discovery_encode(message, &station->auth, frame + HEADER_BYTES,
                                               sizeof(frame) - HEADER_BYTES, &body_bytes);
    if (err != 0) {
        return err;
    }
    put_header(frame, station->auth.address, LP0_CODEC_DISCOVERY_PORT, body_bytes);
    const lp0_station_phy_t phy = discovery_phy(station, true);
    station->phase = phase;
    station->tx_started_ms = at_ms;
    station->port.transmit(station->port.context, &phy, frame, HEADER_BYTES + body_bytes, at_ms);
    return 0;
}

/* A session frame on the offload channel. Every one takes a fresh counter. */
static int send_session(lp0_station_t *station, enum lp0_codec_kind kind, const uint8_t *body, size_t body_bytes,
                        int64_t now_ms, int64_t at_ms, lp0_station_phase_t phase)
{
    uint16_t counter;
    if (!station->port.next_counter(station->port.context, &counter)) {
        return -EIO;
    }
    uint8_t frame[LORA_MAX_FRAME_SIZE];
    size_t written = 0;
    const int err = lp0_codec_frame_encode(&station->session, kind, body, body_bytes, counter, now_ms, frame,
                                           sizeof(frame), &written);
    station->session.tx_counter = counter; /* used up, also when the frame was not built */
    if (err != 0) {
        return err;
    }
    const lp0_station_phy_t phy = profile_phy(&station->acceptance.profile, true);
    station->phase = phase;
    station->tx_started_ms = at_ms;
    station->port.transmit(station->port.context, &phy, frame, written, at_ms);
    return 0;
}

/* ---- a session's clock ---- */

static void peer_frame_admitted(lp0_station_t *station, uint16_t counter, int64_t now_ms)
{
    station->session.rx_counter = counter;
    station->inactive_at_ms = now_ms + INACTIVITY_ALLOWANCE_MS(station->max_airtime_ms);
    station->session.deadline_ms = station->inactive_at_ms;
}

static void visit_lost(lp0_station_t *station)
{
    station->counters.visits_lost++;
    listen_for_discover(station);
}

/* ---- discovery ---- */

static void on_status(lp0_station_t *station, const uint8_t *body, size_t body_bytes, const lp0_station_frame_t *meta)
{
    struct lp0_codec_status status;
    if (lp0_codec_status_decode(body, body_bytes, &station->auth, &status) != 0 ||
        /* the inner frame is the sender's own report: an unconfirmed uplink on the statistics port */
        status.inner[0] != 0x40 || status.inner[5] != 0 || status.inner[8] != STATISTICS_FPORT ||
        !station->port.storage_ready(station->port.context)) {
        station->counters.rejected++;
        return;
    }
    lp0_station_frame_t frame = *meta;
    frame.inner = status.inner;
    frame.length = status.inner_length;
    memcpy(frame.source_eui, status.station_eui, sizeof(frame.source_eui));
    if (station->port.store(station->port.context, &frame)) {
        station->counters.frames_saved++;
    } else {
        station->counters.frames_not_saved++;
    }
}

static void on_discover(lp0_station_t *station, const uint8_t *body, size_t body_bytes, int64_t received_ms)
{
    struct lp0_codec_discovery request;
    const uint8_t stations = station->settings.node[2] > 0 ? station->settings.node[2] : 1;
    uint32_t airtime = 0;
    uint32_t delay = 0;
    /* Not for us, or not now: stay silent. There is no "busy" answer to a DISCOVER. */
    if (lp0_codec_discovery_decode(body, body_bytes, &station->auth, NULL, &request) != 0 ||
        request.kind != LP0_CODEC_DISCOVER || (request.capabilities & LP0_CODEC_CAP_HANDOVER) == 0 ||
        request.station_count != stations || !station->port.storage_ready(station->port.context) ||
        airtime_ms(station, LP0_CODEC_SELECTION_SIZE + HEADER_BYTES, &airtime) != 0 ||
        lp0_slot_delay_with_preparation_ms(request.response_window_ms, station->settings.node[1], request.station_count,
                                           airtime, lp0_handover_preparation_ms(), &delay) != 0 ||
        !station->port.next_counter(station->port.context, &station->offer_counter)) {
        station->counters.rejected++;
        return;
    }

    struct lp0_codec_discovery offer = request;
    offer.kind = LP0_CODEC_OFFER;
    offer.counter = station->offer_counter;
    memcpy(offer.station_nonce, station->nonce, sizeof(offer.station_nonce));
    memcpy(offer.station_eui, station->settings.eui, sizeof(offer.station_eui));
    if (++station->last_session_id == 0) {
        ++station->last_session_id;
    }
    offer.session_id = station->last_session_id;
    offer.slot = station->settings.node[1];
    offer.readiness = LP0_CODEC_READY;
    station->offer = offer;
    station->discover_counter = request.counter;
    station->discovery_until_ms =
        received_ms + request.response_window_ms + airtime + 2 * (int64_t)LP0_SELECTION_REPLY_GUARD_MS;
    /* The slot is counted from the end of the DISCOVER, the same instant the tracker counts from. */
    if (send_discovery(station, &offer, received_ms + delay, LP0_STATION_OFFER_TX) != 0) {
        station->counters.rejected++;
        listen_for_discover(station);
    }
}

static void on_select(lp0_station_t *station, const uint8_t *body, size_t body_bytes, int64_t received_ms)
{
    struct lp0_codec_discovery select;
    if (lp0_codec_discovery_decode(body, body_bytes, &station->auth, &station->offer, &select) != 0 ||
        select.kind != LP0_CODEC_SELECT || select.counter <= station->discover_counter ||
        (uint32_t)select.counter - station->discover_counter > COUNTER_WINDOW) {
        station->counters.rejected++;
        return;
    }
    if (memcmp(select.station_eui, station->settings.eui, sizeof(select.station_eui)) != 0) {
        /* The tracker chose another station. */
        listen_for_discover(station);
        return;
    }
    if (lp0_codec_discovery_match(&station->offer, &select, received_ms, station->discovery_until_ms) != 0) {
        station->counters.rejected++;
        return;
    }

    /* From here every failure ends the attempt: the tracker waits for exactly one ACCEPT. */
    struct lp0_codec_discovery accept = select;
    accept.kind = LP0_CODEC_ACCEPT;
    accept.readiness = LP0_CODEC_READY;
    accept.switch_delay_ms = LP0_HANDOVER_SWITCH_MS;
    uint32_t airtime = 0;
    struct lp0_selection_timing timing;
    uint16_t next_retry;
    struct lp0_profile_prepared prepared;
    const int64_t deadline = received_ms + INACTIVITY_ALLOWANCE_MS(station->max_airtime_ms);
    if (airtime_ms(station, LP0_CODEC_ACCEPT_SIZE + HEADER_BYTES, &airtime) != 0 ||
        lp0_handover_selection_schedule(&station->policy, received_ms, select.slot, select.station_count, airtime,
                                        &timing) != 0 ||
        /* One fixed offload channel per station id. */
        lp0_handover_candidate(&station->policy, select.slot, select.station_count, 0, &accept.profile, &next_retry) !=
            0 ||
        lp0_profile_prepare(&accept.profile, &prepared) != 0 ||
        !station->port.next_counter(station->port.context, &accept.counter) ||
        lp0_codec_session_init(&select, &accept, &station->auth, true, received_ms, deadline, &station->session) != 0) {
        station->counters.rejected++;
        listen_for_discover(station);
        return;
    }
    station->selection = select;
    station->acceptance = accept;
    station->max_airtime_ms = prepared.max_airtime_ms;
    station->inactive_at_ms = deadline;
    station->discovery_until_ms = timing.until_ms;
    station->accept_at_ms = timing.reply_at_ms;
    if (send_discovery(station, &accept, timing.reply_at_ms, LP0_STATION_ACCEPT_TX) != 0) {
        station->counters.rejected++;
        listen_for_discover(station);
        return;
    }
    station->counters.visits_opened++;
}

/* ---- the session ---- */

static void send_receipt(lp0_station_t *station, int64_t now_ms)
{
    uint8_t body[LP0_CODEC_WINDOW_ACK_SIZE];
    size_t body_bytes = 0;
    if (lp0_codec_window_ack_encode(station->window, station->slots, station->saved_slots, station->storage_stop, body,
                                    sizeof(body), &body_bytes) != 0 ||
        send_session(station, LP0_CODEC_SAVE_ACK, body, body_bytes, now_ms, now_ms + SERVICE_DELAY_MS,
                     LP0_STATION_RECEIPT_TX) != 0) {
        visit_lost(station);
    }
}

/* A DATA or RECEIPT_REQUEST for a window: the current one, or the next one opening. */
static bool window_admitted(lp0_station_t *station, uint16_t id, uint8_t slots)
{
    if (id == station->window) {
        return slots == station->slots;
    }
    /* A new window follows the last one, and only after the last one's receipt went out. */
    if (id != (uint16_t)(station->window + 1u) || id == 0 || station->receipt_requested) {
        return false;
    }
    station->window = id;
    station->slots = slots;
    station->received_slots = 0;
    station->saved_slots = 0;
    memset(&station->reassembly, 0, sizeof(station->reassembly));
    return true;
}

static void on_data(lp0_station_t *station, const uint8_t *raw, size_t length, const lp0_station_frame_t *meta)
{
    static struct lp0_codec_frame frame; /* too large for a small stack; one caller at a time */
    if (lp0_codec_frame_decode(&station->session, raw, length, LP0_CODEC_DATA, NULL, 0, meta->received_ms, &frame) != 0 ||
        !station->ready_sent || !window_admitted(station, frame.window.id, frame.window.length)) {
        station->counters.rejected++;
        return;
    }
    static uint8_t inner[1 + LP0_CODEC_INNER_MAX];
    size_t inner_bytes = 0;
    const int err = lp0_codec_reassemble(&station->reassembly, &frame, inner + 1, &inner_bytes);
    if (err != 0 && err != -EAGAIN) {
        station->counters.rejected++;
        return;
    }
    peer_frame_admitted(station, frame.counter, meta->received_ms);
    station->phase = LP0_STATION_RECEIVING;
    if (err == 0) {
        const uint8_t slot = frame.window.slot;
        const uint8_t bit = (uint8_t)(1u << slot);
        uint8_t identity[16];
        inner[0] = (uint8_t)inner_bytes;
        if (lp0_codec_data_identity(&station->session, inner, inner_bytes + 1, identity) != 0) {
            station->counters.rejected++;
            return;
        }
        if (station->received_slots & bit) {
            /* A resend. The same frame needs nothing more; another frame in the same slot is refused. */
            if (!lp0_crypto_equal(identity, station->identities[slot], sizeof(identity))) {
                station->counters.rejected++;
                return;
            }
        } else {
            station->received_slots |= bit;
            memcpy(station->identities[slot], identity, sizeof(identity));
            lp0_station_frame_t stored = *meta;
            stored.inner = inner + 1;
            stored.length = inner_bytes;
            memcpy(stored.source_eui, station->selection.tracker_eui, sizeof(stored.source_eui));
            stored.session_id = station->session.session_id;
            stored.window = frame.window.id;
            stored.slot = slot;
            /* Storage first. The bit in the receipt is set only for a frame that is safely kept. */
            if (!station->storage_stop && station->port.store(station->port.context, &stored)) {
                station->saved_slots |= bit;
                station->counters.frames_saved++;
            } else {
                station->storage_stop = true;
                station->counters.frames_not_saved++;
            }
        }
    }
    if (frame.window.ack_req) {
        station->receipt_requested = true;
        send_receipt(station, meta->received_ms);
    }
}

static void on_control(lp0_station_t *station, const uint8_t *raw, size_t length, int64_t received_ms)
{
    static struct lp0_codec_frame frame;
    const enum lp0_codec_kind kind = (enum lp0_codec_kind)raw[SESSION_KIND_OFFSET];
    if ((kind != LP0_CODEC_LINK_PROBE && kind != LP0_CODEC_RECEIPT_REQUEST && kind != LP0_CODEC_FINISH) ||
        lp0_codec_frame_decode(&station->session, raw, length, kind, NULL, 0, received_ms, &frame) != 0) {
        station->counters.rejected++;
        return;
    }
    switch (kind) {
    case LP0_CODEC_LINK_PROBE:
        if (station->phase != LP0_STATION_LINK) {
            station->counters.rejected++;
            return;
        }
        peer_frame_admitted(station, frame.counter, received_ms);
        {
            /* Not before the quiet time after the switch is over. */
            const int64_t at = received_ms + SERVICE_DELAY_MS > station->probe_at_ms ? received_ms + SERVICE_DELAY_MS
                                                                                     : station->probe_at_ms;
            if (send_session(station, LP0_CODEC_LINK_READY, NULL, 0, received_ms, at, LP0_STATION_READY_TX) != 0) {
                visit_lost(station);
            }
        }
        return;
    case LP0_CODEC_RECEIPT_REQUEST:
        if (station->phase == LP0_STATION_TERMINAL || !station->ready_sent ||
            !window_admitted(station, frame.window.id, frame.window.length)) {
            station->counters.rejected++;
            return;
        }
        peer_frame_admitted(station, frame.counter, received_ms);
        station->receipt_requested = true;
        send_receipt(station, received_ms);
        return;
    case LP0_CODEC_FINISH:
        if (!station->ready_sent || frame.length != 1 ||
            (station->finished && frame.body[0] != station->completion) ||
            (station->receipt_requested && frame.body[0] != LP0_CODEC_PARTIAL)) {
            station->counters.rejected++;
            return;
        }
        peer_frame_admitted(station, frame.counter, received_ms);
        if (!station->finished) {
            station->finished = true;
            station->completion = frame.body[0];
            station->terminal_until_ms = received_ms + TERMINAL_ALLOWANCE_MS(station->max_airtime_ms);
            station->counters.visits_finished++;
        }
        if (send_session(station, LP0_CODEC_FINISH_ACK, &station->completion, 1, received_ms,
                         received_ms + SERVICE_DELAY_MS, LP0_STATION_FINISH_ACK_TX) != 0) {
            visit_lost(station);
        }
        return;
    default:
        return;
    }
}

/* ---- the events ---- */

int lp0_station_start(lp0_station_t *station, const struct lp0_settings_snapshot *settings,
                      const lp0_station_port_t *port, int64_t now_ms)
{
    (void)now_ms;
    static const uint8_t NO_EUI[8];
    if (station == NULL || settings == NULL || port == NULL || port->listen == NULL || port->transmit == NULL ||
        port->store == NULL || port->storage_ready == NULL || port->random == NULL || port->next_counter == NULL ||
        settings->node[0] != 2 || settings->node[1] >= (settings->node[2] > 0 ? settings->node[2] : 1) ||
        memcmp(settings->eui, NO_EUI, sizeof(NO_EUI)) == 0) {
        return -EINVAL;
    }
    memset(station, 0, sizeof(*station));
    station->port = *port;
    station->settings = *settings;
    /* The channel plan and every delay of a visit, as the firmware works them out. */
    int err = lp0_handover_prepare(settings, &station->policy);
    if (err != 0) {
        return err;
    }
    struct lp0_profile_prepared prepared;
    err = lp0_profile_prepare(&station->policy.plan.profile, &prepared);
    if (err != 0) {
        return err;
    }
    station->params = prepared.params;
    station->max_airtime_ms = prepared.max_airtime_ms;
    listen_for_discover(station);
    return 0;
}

void lp0_station_on_frame(lp0_station_t *station, const uint8_t *raw, size_t length, int64_t received_ms,
                          int16_t rssi_dbm, int8_t snr_db)
{
    /* Only LP0 frames: the two sync bytes, and a length that matches. */
    if (length <= HEADER_BYTES || length > LORA_MAX_FRAME_SIZE || raw[0] != (LP0_CUSTOM_HEADER_SYNC_BYTES >> 8) ||
        raw[1] != (LP0_CUSTOM_HEADER_SYNC_BYTES & 0xFF) || raw[7] != length - HEADER_BYTES) {
        station->counters.rejected++;
        return;
    }
    const uint8_t port = raw[6];
    const uint8_t *body = raw + HEADER_BYTES;
    const size_t body_bytes = length - HEADER_BYTES;
    lp0_station_frame_t meta = {.rssi_dbm = rssi_dbm, .snr_db = snr_db, .received_ms = received_ms};

    switch (station->phase) {
    case LP0_STATION_LISTENING:
        if (port != LP0_CODEC_DISCOVERY_PORT || body_bytes <= KIND_OFFSET) {
            break;
        }
        /* The key is the cluster's; the address is the sender's, taken from the header and
           believed only when the MAC fits. */
        station->auth = station->settings.link;
        for (size_t i = 0; i < 4; i++) {
            station->auth.address[i] = raw[5 - i];
        }
        meta.phy = discovery_phy(station, false);
        if (body[KIND_OFFSET] == LP0_CODEC_STATUS) {
            on_status(station, body, body_bytes, &meta);
        } else {
            on_discover(station, body, body_bytes, received_ms);
        }
        return;
    case LP0_STATION_PENDING:
        if (port != LP0_CODEC_DISCOVERY_PORT) {
            break;
        }
        /* The same tracker as the DISCOVER. */
        for (size_t i = 0; i < 4; i++) {
            if (raw[5 - i] != station->auth.address[i]) {
                station->counters.rejected++;
                return;
            }
        }
        on_select(station, body, body_bytes, received_ms);
        return;
    case LP0_STATION_LINK:
    case LP0_STATION_RECEIVING:
    case LP0_STATION_TERMINAL:
        meta.phy = profile_phy(&station->acceptance.profile, false);
        if (port == LP0_CODEC_DATA_PORT && station->phase != LP0_STATION_TERMINAL) {
            on_data(station, raw, length, &meta);
            return;
        }
        if (port == LP0_CODEC_CONTROL_PORT && length > SESSION_KIND_OFFSET) {
            on_control(station, raw, length, received_ms);
            return;
        }
        break;
    default:
        break; /* the radio is sending; nothing is expected */
    }
    station->counters.rejected++;
}

void lp0_station_on_tx_done(lp0_station_t *station, int64_t done_ms)
{
    switch (station->phase) {
    case LP0_STATION_OFFER_TX: {
        station->phase = LP0_STATION_PENDING;
        const lp0_station_phy_t phy = discovery_phy(station, false);
        station->port.listen(station->port.context, &phy);
        return;
    }
    case LP0_STATION_ACCEPT_TX: {
        /* Both sides count the switch from the end of the ACCEPT. */
        struct lp0_handover_timing timing;
        if (lp0_handover_schedule(&station->policy, done_ms, station->acceptance.switch_delay_ms, &timing) != 0) {
            visit_lost(station);
            return;
        }
        station->switch_at_ms = timing.switch_at_ms;
        station->probe_at_ms = timing.probe_at_ms;
        station->link_until_ms = timing.link_until_ms;
        station->offload_phy = profile_phy(&station->acceptance.profile, false);
        station->phase = LP0_STATION_SWITCH_WAIT;
        return;
    }
    case LP0_STATION_READY_TX:
        station->ready_sent = true;
        station->phase = LP0_STATION_LINK; /* a repeated PROBE gets another READY */
        listen_on_offload_channel(station);
        return;
    case LP0_STATION_RECEIPT_TX:
        station->receipt_requested = false;
        station->phase = LP0_STATION_RECEIVING;
        listen_on_offload_channel(station);
        return;
    case LP0_STATION_FINISH_ACK_TX:
        station->phase = LP0_STATION_TERMINAL;
        listen_on_offload_channel(station);
        return;
    default:
        return;
    }
}

void lp0_station_on_tick(lp0_station_t *station, int64_t now_ms)
{
    switch (station->phase) {
    case LP0_STATION_PENDING:
        if (now_ms >= station->discovery_until_ms) {
            listen_for_discover(station); /* no SELECT: the tracker chose nobody, or another */
        }
        return;
    case LP0_STATION_SWITCH_WAIT:
        if (now_ms >= station->switch_at_ms) {
            station->phase = LP0_STATION_LINK;
            listen_on_offload_channel(station);
        }
        return;
    case LP0_STATION_LINK:
        if (now_ms >= (station->ready_sent ? station->inactive_at_ms : station->link_until_ms)) {
            visit_lost(station);
        }
        return;
    case LP0_STATION_RECEIVING:
        if (now_ms >= station->inactive_at_ms) {
            visit_lost(station);
        }
        return;
    case LP0_STATION_TERMINAL:
        if (now_ms >= station->terminal_until_ms) {
            listen_for_discover(station);
        }
        return;
    case LP0_STATION_OFFER_TX:
    case LP0_STATION_ACCEPT_TX:
    case LP0_STATION_READY_TX:
    case LP0_STATION_RECEIPT_TX:
    case LP0_STATION_FINISH_ACK_TX:
        /* The radio never reported the end of a transmission. */
        if (now_ms >= station->tx_started_ms + TX_WATCHDOG_MS) {
            visit_lost(station);
        }
        return;
    default:
        return;
    }
}
