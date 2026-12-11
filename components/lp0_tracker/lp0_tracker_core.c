/*
 * The LP0 test tracker, see lp0_tracker_core.h. Plain C.
 */

#include "lp0_tracker_core.h"

#include <errno.h>
#include <string.h>

#include "lp0_profile.h"
#include "lp0_timing.h"

#define HEADER_BYTES        8u    /* 42 69, address reversed, port, body length */
#define COUNTER_WINDOW      4097u /* how far a peer's counter may run ahead */
#define SERVICE_DELAY_MS    20    /* between deciding to send and the frame on air */
#define TX_WATCHDOG_MS      10000

/* The delays and allowances of the firmware's tracker (lp0.c at 891dc4a), in milliseconds. */
#define DATA_SPACING_MS     1750  /* from the start of one DATA frame to the next */
#define HANDOVER_TIMEOUT_MS 5000u
#define PROBES_MAX          3u
#define RECEIPT_REQUESTS_MAX 2u
#define REPAIRS_MAX         2u
#define FINISH_ATTEMPTS_MAX 3u
#define SAVE_ALLOWANCE_MS(airtime)     (11000u * 3u + 2u * (airtime) + 2500u + 2u * CONFIG_LP0_TIMING_MARGIN_MS + 100u)
#define CONTROL_WINDOW_MS(airtime)     (30000u + 4u * (airtime))
#define PROGRESS_ALLOWANCE_MS(airtime) \
    (3u * (SAVE_ALLOWANCE_MS(airtime) + 10u * ((airtime) + DATA_SPACING_MS)) + 60000u + CONTROL_WINDOW_MS(airtime) + \
     30000u + 2000u)
#define FINISH_ALLOWANCE_MS(airtime) \
    (3u * (HANDOVER_TIMEOUT_MS + 2u * (airtime) + 2u * CONFIG_LP0_RX_SETUP_MARGIN_MS))

/* ---- radio settings ---- */

/* The discovery channel: the tracker sends on tx_hz with standard IQ and hears a station,
   which sends inverted, on rx_hz. */
static lp0_station_phy_t discovery_phy(const lp0_tracker_t *tracker, bool transmit)
{
    return (lp0_station_phy_t){
        .frequency_hz = transmit ? tracker->settings.tx_hz : tracker->settings.rx_hz,
        .spreading_factor = tracker->settings.radio[0],
        .bandwidth_khz =
            (uint16_t)(lr11xx_radio_get_lora_bw_in_hz((lr11xx_radio_lora_bw_t)tracker->settings.radio[1]) / 1000u),
        .coding_rate = tracker->settings.radio[2],
        .preamble_symbols = 8,
        .iq_inverted = !transmit,
    };
}

static lp0_station_phy_t offload_phy(const lp0_tracker_t *tracker, bool transmit)
{
    const struct lp0_codec_profile *profile = &tracker->acceptance.profile;
    return (lp0_station_phy_t){
        .frequency_hz = profile->frequency_hz,
        .spreading_factor = profile->spreading_factor,
        .bandwidth_khz = (uint16_t)(125u << profile->bandwidth),
        .coding_rate = profile->coding_rate,
        .preamble_symbols = profile->preamble_symbols,
        .iq_inverted = !transmit,
    };
}

static void listen_on_offload_channel(lp0_tracker_t *tracker)
{
    const lp0_station_phy_t phy = offload_phy(tracker, false);
    tracker->port.listen(tracker->port.context, &phy);
}

/* ---- the end of an attempt or a visit ---- */

static void go_idle(lp0_tracker_t *tracker)
{
    tracker->in_session = false;
    tracker->linked = false;
    tracker->has_candidate = false;
    tracker->discovery_until_ms = 0;
    memset(&tracker->session, 0, sizeof(tracker->session));
    tracker->phase = LP0_TRACKER_IDLE;
    /* Nothing is expected between visits; the radio is left on the discovery channel. */
    const lp0_station_phy_t phy = discovery_phy(tracker, false);
    tracker->port.listen(tracker->port.context, &phy);
}

static void visit_lost(lp0_tracker_t *tracker)
{
    tracker->counters.visits_lost++;
    go_idle(tracker);
}

/* The session lives until `until_ms`; the codec refuses frames after it. */
static void progress_until(lp0_tracker_t *tracker, int64_t until_ms)
{
    tracker->progress_until_ms = until_ms;
    tracker->session.deadline_ms = until_ms;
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

/* DISCOVER or SELECT on the discovery channel. A DISCOVER goes out with the long preamble
   that wakes a station whose radio sleeps between listens. */
static int send_discovery(lp0_tracker_t *tracker, const struct lp0_codec_discovery *message, int64_t at_ms,
                          lp0_tracker_phase_t phase)
{
    uint8_t frame[HEADER_BYTES + LP0_CODEC_ACCEPT_SIZE + 16];
    size_t body_bytes = 0;
    int err = lp0_codec_discovery_encode(message, &tracker->auth, frame + HEADER_BYTES, sizeof(frame) - HEADER_BYTES,
                                         &body_bytes);
    if (err != 0) {
        return err;
    }
    put_header(frame, tracker->auth.address, LP0_CODEC_DISCOVERY_PORT, body_bytes);
    lp0_station_phy_t phy = discovery_phy(tracker, true);
    if (message->kind == LP0_CODEC_DISCOVER) {
        uint16_t symbols = 0;
        err = lp0_wake_preamble_symbols(&tracker->params, &symbols);
        if (err != 0) {
            return err;
        }
        if (symbols > phy.preamble_symbols) {
            phy.preamble_symbols = symbols;
        }
    }
    tracker->phase = phase;
    tracker->tx_started_ms = at_ms;
    tracker->port.transmit(tracker->port.context, &phy, frame, HEADER_BYTES + body_bytes, at_ms);
    return 0;
}

/* A session frame on the offload channel. Every one takes a fresh counter. */
static int send_session(lp0_tracker_t *tracker, enum lp0_codec_kind kind, const uint8_t *body, size_t body_bytes,
                        int64_t now_ms, lp0_tracker_phase_t phase)
{
    uint16_t counter;
    if (!tracker->port.next_counter(tracker->port.context, &counter)) {
        return -EIO;
    }
    uint8_t frame[LORA_MAX_FRAME_SIZE];
    size_t written = 0;
    const int err = lp0_codec_frame_encode(&tracker->session, kind, body, body_bytes, counter, now_ms, frame,
                                           sizeof(frame), &written);
    tracker->session.tx_counter = counter; /* used up, also when the frame was not built */
    if (err != 0) {
        return err;
    }
    if (kind == LP0_CODEC_DATA) {
        tracker->sent.counter = counter;
    }
    const lp0_station_phy_t phy = offload_phy(tracker, true);
    tracker->phase = phase;
    tracker->tx_started_ms = now_ms + SERVICE_DELAY_MS;
    tracker->port.transmit(tracker->port.context, &phy, frame, written, now_ms + SERVICE_DELAY_MS);
    return 0;
}

/* The next fragment of the frame in the current slot. */
static void send_data(lp0_tracker_t *tracker, int64_t now_ms)
{
    const uint8_t *inner = tracker->frames[tracker->slot];
    const size_t inner_bytes = tracker->lengths[tracker->slot];
    const uint8_t fragments = inner_bytes > LP0_CODEC_FRAGMENT_MAX ? 2 : 1;
    const size_t offset = (size_t)tracker->fragment * LP0_CODEC_FRAGMENT_MAX;
    const size_t chunk = MIN(inner_bytes - offset, (size_t)LP0_CODEC_FRAGMENT_MAX);
    uint8_t records[3 + LP0_CODEC_FRAGMENT_MAX];
    records[0] = tracker->fragment;
    records[1] = fragments;
    records[2] = (uint8_t)inner_bytes;
    memcpy(records + 3, inner + offset, chunk);
    const struct lp0_codec_window header = {
        .id = tracker->window,
        .slot = tracker->slot,
        .length = tracker->slots,
        /* The last frame of a round asks for the receipt, on its last fragment. */
        .ack_req = tracker->receipt_wanted && tracker->fragment + 1 == fragments,
    };
    uint8_t body[LP0_CODEC_BODY_MAX];
    size_t body_bytes = 0;
    tracker->next_data_ms = now_ms + DATA_SPACING_MS;
    if (lp0_codec_window_data_encode(&header, records, 3 + chunk, body, sizeof(body), &body_bytes) != 0 ||
        send_session(tracker, LP0_CODEC_DATA, body, body_bytes, now_ms, LP0_TRACKER_DATA_TX) != 0) {
        visit_lost(tracker);
    }
}

/* ---- a session ---- */

/* Send the frames in `turn`, the lowest slot first. */
static void begin_round(lp0_tracker_t *tracker, uint8_t turn, int64_t now_ms)
{
    tracker->turn = turn;
    tracker->slot = 0;
    while ((turn & (1u << tracker->slot)) == 0) {
        tracker->slot++;
    }
    tracker->fragment = 0;
    tracker->receipt_wanted = (turn & (uint8_t) ~(1u << tracker->slot)) == 0;
    if (tracker->next_data_ms < now_ms + CONFIG_LP0_RX_SETUP_MARGIN_MS) {
        tracker->next_data_ms = now_ms + CONFIG_LP0_RX_SETUP_MARGIN_MS;
    }
    tracker->phase = LP0_TRACKER_DATA_WAIT;
}

static void finish(lp0_tracker_t *tracker, uint8_t completion, int64_t now_ms)
{
    tracker->completion = completion;
    tracker->attempts = 0;
    progress_until(tracker, now_ms + FINISH_ALLOWANCE_MS(tracker->max_airtime_ms));
    tracker->ready_at_ms = now_ms + CONFIG_LP0_RX_SETUP_MARGIN_MS;
    tracker->phase = LP0_TRACKER_FINISH_WAIT;
}

/* Ask the platform for the next window and start sending it, or finish when nothing is left. */
static void next_window(lp0_tracker_t *tracker, int64_t now_ms)
{
    progress_until(tracker, now_ms + PROGRESS_ALLOWANCE_MS(tracker->max_airtime_ms));
    if (tracker->window == UINT16_MAX) {
        finish(tracker, LP0_CODEC_PARTIAL, now_ms);
        return;
    }
    uint8_t slots = tracker->port.window(tracker->port.context, tracker->frames, tracker->lengths);
    if (slots > LP0_CODEC_WINDOW_MAX) {
        slots = LP0_CODEC_WINDOW_MAX;
    }
    if (slots == 0) {
        finish(tracker, LP0_CODEC_COMPLETE, now_ms);
        return;
    }
    tracker->window++;
    tracker->slots = slots;
    tracker->saved = 0;
    tracker->repairs = 0;
    tracker->receipt_requests = 0;
    tracker->sent = (struct lp0_codec_frame_ref){.window_id = tracker->window, .window_length = slots, .count = 1};
    tracker->counters.frames_sent += slots;
    begin_round(tracker, (uint8_t)((1u << slots) - 1u), now_ms);
}

/* The station's receipt for the window: go on, repair, or stop. */
static void on_receipt(lp0_tracker_t *tracker, const struct lp0_codec_frame *frame, int64_t now_ms)
{
    tracker->session.rx_counter = frame->counter;
    tracker->saved |= frame->receipt.saved_slots;
    const uint8_t all = (uint8_t)((1u << tracker->slots) - 1u);
    const uint8_t missing = all & (uint8_t)~tracker->saved;
    if (missing != 0 && !frame->receipt.stop && tracker->repairs < REPAIRS_MAX) {
        tracker->repairs++;
        tracker->receipt_requests = 0;
        begin_round(tracker, missing, now_ms);
        return;
    }
    for (uint8_t slot = 0; slot < tracker->slots; slot++) {
        if (tracker->saved & (1u << slot)) {
            tracker->counters.frames_confirmed++;
        }
    }
    tracker->port.settled(tracker->port.context, tracker->slots, tracker->saved & all);
    if (frame->receipt.stop || missing != 0) {
        finish(tracker, LP0_CODEC_PARTIAL, now_ms);
    } else {
        next_window(tracker, now_ms);
    }
}

/* No receipt came for the window, also not after asking. */
static void window_unanswered(lp0_tracker_t *tracker, int64_t now_ms)
{
    const uint8_t all = (uint8_t)((1u << tracker->slots) - 1u);
    for (uint8_t slot = 0; slot < tracker->slots; slot++) {
        if (tracker->saved & (1u << slot)) {
            tracker->counters.frames_confirmed++;
        }
    }
    tracker->port.settled(tracker->port.context, tracker->slots, tracker->saved & all);
    finish(tracker, LP0_CODEC_PARTIAL, now_ms);
}

/* The round is out, or the receipt was asked for again: wait for the receipt. */
static void await_receipt(lp0_tracker_t *tracker, int64_t done_ms)
{
    tracker->window_end_ms =
        MIN(tracker->progress_until_ms, done_ms + (int64_t)SAVE_ALLOWANCE_MS(tracker->max_airtime_ms));
    tracker->phase = LP0_TRACKER_RECEIPT_RX;
    listen_on_offload_channel(tracker);
}

/* ---- discovery ---- */

static void on_offer(lp0_tracker_t *tracker, const uint8_t *body, size_t body_bytes, int64_t received_ms,
                     int16_t rssi_dbm)
{
    struct lp0_codec_discovery offer;
    if (lp0_codec_discovery_decode(body, body_bytes, &tracker->auth, &tracker->discover, &offer) != 0 ||
        offer.kind != LP0_CODEC_OFFER ||
        lp0_codec_discovery_match(&tracker->discover, &offer, received_ms, tracker->discovery_until_ms) != 0 ||
        received_ms >= tracker->window_end_ms) {
        tracker->counters.rejected++;
        return;
    }
    /* The strongest station wins; of two equally strong ones, the lower EUI. */
    if (tracker->has_candidate &&
        (memcmp(tracker->candidate.station_eui, offer.station_eui, sizeof(offer.station_eui)) == 0 ||
         rssi_dbm < tracker->candidate_rssi_dbm ||
         (rssi_dbm == tracker->candidate_rssi_dbm &&
          memcmp(offer.station_eui, tracker->candidate.station_eui, sizeof(offer.station_eui)) >= 0))) {
        return;
    }
    tracker->candidate = offer;
    tracker->candidate_rssi_dbm = rssi_dbm;
    tracker->has_candidate = true;
}

/* The response window is over: choose the best station, or give up until the next DISCOVER. */
static void select_station(lp0_tracker_t *tracker, int64_t now_ms)
{
    if (!tracker->has_candidate) {
        tracker->counters.unanswered++;
        go_idle(tracker);
        return;
    }
    tracker->selection = tracker->candidate;
    tracker->offer_counter = tracker->candidate.counter;
    tracker->selection.kind = LP0_CODEC_SELECT;
    if (!tracker->port.next_counter(tracker->port.context, &tracker->selection.counter) ||
        tracker->selection.counter <= tracker->discover.counter ||
        (uint32_t)tracker->selection.counter - tracker->discover.counter > COUNTER_WINDOW ||
        send_discovery(tracker, &tracker->selection, now_ms + CONFIG_LP0_RX_SETUP_MARGIN_MS, LP0_TRACKER_SELECT_TX) !=
            0) {
        tracker->counters.rejected++;
        go_idle(tracker);
    }
}

static void on_accept(lp0_tracker_t *tracker, const uint8_t *body, size_t body_bytes, int64_t received_ms)
{
    struct lp0_codec_discovery accept;
    if (lp0_codec_discovery_decode(body, body_bytes, &tracker->auth, &tracker->selection, &accept) != 0 ||
        accept.kind != LP0_CODEC_ACCEPT ||
        received_ms < tracker->accept_timing.reply_at_ms - (int64_t)LP0_SELECTION_RX_GUARD_MS ||
        received_ms >= tracker->accept_timing.until_ms || accept.counter <= tracker->offer_counter ||
        (uint32_t)accept.counter - tracker->offer_counter > COUNTER_WINDOW) {
        tracker->counters.rejected++;
        return;
    }
    const int match = lp0_codec_discovery_match(&tracker->selection, &accept, received_ms, tracker->discovery_until_ms);
    if (match == -EBUSY) {
        /* The station cannot take the visit now. */
        visit_lost(tracker);
        return;
    }
    /* Only the channel that belongs to this station's slot, and never the discovery channel. */
    struct lp0_profile_prepared prepared;
    struct lp0_handover_timing timing;
    if (match != 0 || (accept.capabilities & LP0_CODEC_CAP_HANDOVER) == 0 ||
        accept.profile.frequency_hz == tracker->settings.tx_hz || accept.profile.frequency_hz == tracker->settings.rx_hz ||
        accept.switch_delay_ms != LP0_HANDOVER_SWITCH_MS ||
        lp0_handover_admit(&tracker->policy, accept.slot, &accept.profile, &prepared) != 0) {
        tracker->counters.rejected++;
        return;
    }
    /* From here every failure ends the attempt. Both sides count the switch from the end of the ACCEPT. */
    if (lp0_handover_schedule(&tracker->policy, received_ms, accept.switch_delay_ms, &timing) != 0 ||
        lp0_codec_session_init(&tracker->selection, &accept, &tracker->auth, false, received_ms, timing.link_until_ms,
                               &tracker->session) != 0) {
        visit_lost(tracker);
        return;
    }
    tracker->acceptance = accept;
    tracker->max_airtime_ms = prepared.max_airtime_ms;
    tracker->in_session = true;
    tracker->linked = false;
    tracker->switch_at_ms = timing.switch_at_ms;
    tracker->probe_at_ms = timing.probe_at_ms;
    tracker->link_until_ms = timing.link_until_ms;
    progress_until(tracker, timing.link_until_ms);
    tracker->probes = 0;
    tracker->window = 0;
    tracker->next_data_ms = 0;
    tracker->counters.visits_opened++;
    tracker->phase = LP0_TRACKER_SWITCH_WAIT;
}

/* ---- the events ---- */

int lp0_tracker_start(lp0_tracker_t *tracker, const struct lp0_settings_snapshot *settings,
                      const lp0_tracker_port_t *port, int64_t now_ms)
{
    (void)now_ms;
    static const uint8_t NO_EUI[8];
    if (tracker == NULL || settings == NULL || port == NULL || port->listen == NULL || port->transmit == NULL ||
        port->random == NULL || port->next_counter == NULL || port->window == NULL || port->settled == NULL ||
        settings->node[0] != 1 || memcmp(settings->eui, NO_EUI, sizeof(NO_EUI)) == 0) {
        return -EINVAL;
    }
    memset(tracker, 0, sizeof(*tracker));
    tracker->port = *port;
    tracker->settings = *settings;
    /* The channel plan and every delay of a visit, as the firmware works them out. */
    int err = lp0_handover_prepare(settings, &tracker->policy);
    if (err != 0) {
        return err;
    }
    struct lp0_profile_prepared prepared;
    err = lp0_profile_prepare(&tracker->policy.plan.profile, &prepared);
    if (err != 0) {
        return err;
    }
    tracker->params = prepared.params;
    tracker->max_airtime_ms = prepared.max_airtime_ms;
    go_idle(tracker);
    return 0;
}

bool lp0_tracker_visit(lp0_tracker_t *tracker, int64_t now_ms)
{
    if (tracker->phase != LP0_TRACKER_IDLE) {
        return false;
    }
    tracker->auth = tracker->settings.link;
    tracker->has_candidate = false;
    struct lp0_codec_discovery *request = &tracker->discover;
    memset(request, 0, sizeof(*request));
    request->kind = LP0_CODEC_DISCOVER;
    request->capabilities = LP0_CODEC_CAP_FRAME_ACK | LP0_CODEC_CAP_WINDOW_ACK | LP0_CODEC_CAP_HANDOVER;
    request->station_count = tracker->settings.node[2] > 0 ? tracker->settings.node[2] : 1;
    memcpy(request->tracker_eui, tracker->settings.eui, sizeof(request->tracker_eui));
    tracker->port.random(tracker->port.context, request->request, sizeof(request->request));
    request->request[0] |= 0x01; /* a request of all zeros is not one */
    /* The window holds one OFFER slot for every station of the cluster. */
    uint32_t airtime = 0, interval = 0;
    if (lp0_airtime_ms(&tracker->params, false, LP0_CODEC_SELECTION_SIZE + HEADER_BYTES, &airtime) != 0 ||
        lp0_discovery_interval_ms((uint32_t)tracker->settings.radio[3] * 1000u, tracker->settings.node[2], airtime,
                                  lp0_handover_preparation_ms(), &interval) != 0 ||
        !tracker->port.next_counter(tracker->port.context, &request->counter)) {
        return false;
    }
    request->response_window_ms = interval;
    tracker->discovery_until_ms = now_ms + interval + 6 * (int64_t)tracker->max_airtime_ms + HANDOVER_TIMEOUT_MS;
    if (send_discovery(tracker, request, now_ms + SERVICE_DELAY_MS, LP0_TRACKER_DISCOVER_TX) != 0) {
        go_idle(tracker);
        return false;
    }
    tracker->counters.discovers++;
    return true;
}

void lp0_tracker_on_frame(lp0_tracker_t *tracker, const uint8_t *raw, size_t length, int64_t received_ms,
                          int16_t rssi_dbm)
{
    if (tracker->phase == LP0_TRACKER_IDLE) {
        return; /* between visits nothing is for the tracker */
    }
    /* Only LP0 frames: the two sync bytes, and a length that matches. */
    if (length <= HEADER_BYTES || length > LORA_MAX_FRAME_SIZE || raw[0] != (LP0_CUSTOM_HEADER_SYNC_BYTES >> 8) ||
        raw[1] != (LP0_CUSTOM_HEADER_SYNC_BYTES & 0xFF) || raw[7] != length - HEADER_BYTES) {
        tracker->counters.rejected++;
        return;
    }
    const uint8_t port = raw[6];
    const uint8_t *body = raw + HEADER_BYTES;
    const size_t body_bytes = length - HEADER_BYTES;
    static struct lp0_codec_frame frame; /* too large for a small stack; one caller at a time */

    switch (tracker->phase) {
    case LP0_TRACKER_OFFER_RX:
    case LP0_TRACKER_ACCEPT_RX:
        /* A station answers under the tracker's own address. */
        for (size_t i = 0; i < 4; i++) {
            if (raw[5 - i] != tracker->auth.address[i]) {
                tracker->counters.rejected++;
                return;
            }
        }
        if (port != LP0_CODEC_DISCOVERY_PORT) {
            break;
        }
        if (tracker->phase == LP0_TRACKER_OFFER_RX) {
            on_offer(tracker, body, body_bytes, received_ms, rssi_dbm);
        } else {
            on_accept(tracker, body, body_bytes, received_ms);
        }
        return;
    case LP0_TRACKER_READY_RX:
        if (port != LP0_CODEC_CONTROL_PORT ||
            lp0_codec_frame_decode(&tracker->session, raw, length, LP0_CODEC_LINK_READY, NULL, 0, received_ms, &frame) !=
                0) {
            break;
        }
        tracker->session.rx_counter = frame.counter;
        tracker->linked = true;
        next_window(tracker, received_ms);
        return;
    case LP0_TRACKER_RECEIPT_RX:
        if (port != LP0_CODEC_CONTROL_PORT ||
            lp0_codec_frame_decode(&tracker->session, raw, length, LP0_CODEC_SAVE_ACK, &tracker->sent, 0, received_ms,
                                   &frame) != 0) {
            break;
        }
        on_receipt(tracker, &frame, received_ms);
        return;
    case LP0_TRACKER_FINISH_RX:
        if (port != LP0_CODEC_CONTROL_PORT ||
            lp0_codec_frame_decode(&tracker->session, raw, length, LP0_CODEC_FINISH_ACK, NULL, tracker->completion,
                                   received_ms, &frame) != 0) {
            break;
        }
        if (tracker->completion == LP0_CODEC_COMPLETE) {
            tracker->counters.visits_complete++;
        } else {
            tracker->counters.visits_partial++;
        }
        go_idle(tracker);
        return;
    default:
        break; /* the radio is sending or waiting; nothing is expected */
    }
    tracker->counters.rejected++;
}

void lp0_tracker_on_tx_done(lp0_tracker_t *tracker, int64_t done_ms)
{
    switch (tracker->phase) {
    case LP0_TRACKER_DISCOVER_TX: {
        /* The stations count their slots from the end of the DISCOVER, and so does the window. */
        uint32_t airtime = 0;
        if (lp0_airtime_ms(&tracker->params, false, LP0_CODEC_SELECTION_SIZE + HEADER_BYTES, &airtime) != 0) {
            go_idle(tracker);
            return;
        }
        tracker->window_end_ms = done_ms + tracker->discover.response_window_ms;
        tracker->discovery_until_ms =
            tracker->window_end_ms + airtime + 2 * (int64_t)LP0_SELECTION_REPLY_GUARD_MS;
        tracker->phase = LP0_TRACKER_OFFER_RX;
        const lp0_station_phy_t phy = discovery_phy(tracker, false);
        tracker->port.listen(tracker->port.context, &phy);
        return;
    }
    case LP0_TRACKER_SELECT_TX: {
        /* The station answers in one slot, counted from the end of the SELECT. */
        uint32_t airtime = 0;
        if (lp0_airtime_ms(&tracker->params, false, LP0_CODEC_ACCEPT_SIZE + HEADER_BYTES, &airtime) != 0 ||
            lp0_handover_selection_schedule(&tracker->policy, done_ms, tracker->selection.slot,
                                            tracker->selection.station_count, airtime, &tracker->accept_timing) != 0) {
            go_idle(tracker);
            return;
        }
        tracker->discovery_until_ms = tracker->accept_timing.until_ms;
        tracker->phase = LP0_TRACKER_ACCEPT_RX;
        const lp0_station_phy_t phy = discovery_phy(tracker, false);
        tracker->port.listen(tracker->port.context, &phy);
        return;
    }
    case LP0_TRACKER_PROBE_TX:
        tracker->window_end_ms = MIN(tracker->link_until_ms, done_ms + (int64_t)tracker->policy.probe_wait_ms);
        tracker->phase = LP0_TRACKER_READY_RX;
        listen_on_offload_channel(tracker);
        return;
    case LP0_TRACKER_DATA_TX: {
        const uint8_t fragments = tracker->lengths[tracker->slot] > LP0_CODEC_FRAGMENT_MAX ? 2 : 1;
        if (tracker->fragment + 1 < fragments) {
            tracker->fragment++;
            tracker->phase = LP0_TRACKER_DATA_WAIT;
            return;
        }
        tracker->turn &= (uint8_t) ~(1u << tracker->slot);
        if (tracker->turn != 0) {
            begin_round(tracker, tracker->turn, done_ms);
        } else {
            await_receipt(tracker, done_ms);
        }
        return;
    }
    case LP0_TRACKER_REQUEST_TX:
        await_receipt(tracker, done_ms);
        return;
    case LP0_TRACKER_FINISH_TX:
        tracker->window_end_ms = MIN(tracker->progress_until_ms,
                                     done_ms + (int64_t)(HANDOVER_TIMEOUT_MS + 2u * tracker->max_airtime_ms));
        tracker->phase = LP0_TRACKER_FINISH_RX;
        listen_on_offload_channel(tracker);
        return;
    default:
        return;
    }
}

void lp0_tracker_on_tx_failed(lp0_tracker_t *tracker)
{
    switch (tracker->phase) {
    case LP0_TRACKER_DISCOVER_TX:
    case LP0_TRACKER_SELECT_TX:
        go_idle(tracker);
        return;
    case LP0_TRACKER_PROBE_TX:
    case LP0_TRACKER_DATA_TX:
    case LP0_TRACKER_REQUEST_TX:
    case LP0_TRACKER_FINISH_TX:
        visit_lost(tracker);
        return;
    default:
        return;
    }
}

void lp0_tracker_on_tick(lp0_tracker_t *tracker, int64_t now_ms)
{
    if (tracker->phase == LP0_TRACKER_IDLE) {
        return;
    }
    /* The deadlines that hold in every phase of their part of a visit. */
    if (tracker->in_session && now_ms >= (tracker->linked ? tracker->progress_until_ms : tracker->link_until_ms)) {
        visit_lost(tracker);
        return;
    }
    if (!tracker->in_session && tracker->phase != LP0_TRACKER_OFFER_RX && now_ms >= tracker->discovery_until_ms) {
        /* No ACCEPT: the station did not hear the SELECT, or chose not to answer. */
        tracker->counters.unanswered++;
        go_idle(tracker);
        return;
    }

    switch (tracker->phase) {
    case LP0_TRACKER_OFFER_RX:
        if (now_ms >= tracker->window_end_ms) {
            select_station(tracker, now_ms);
        }
        return;
    case LP0_TRACKER_SWITCH_WAIT:
        if (now_ms >= tracker->switch_at_ms) {
            listen_on_offload_channel(tracker);
            tracker->ready_at_ms = tracker->probe_at_ms;
            tracker->phase = LP0_TRACKER_PROBE_WAIT;
        }
        return;
    case LP0_TRACKER_PROBE_WAIT:
        if (now_ms >= tracker->ready_at_ms && now_ms >= tracker->probe_at_ms) {
            if (tracker->probes >= PROBES_MAX ||
                now_ms + tracker->max_airtime_ms + CONFIG_LP0_RX_SETUP_MARGIN_MS >= tracker->link_until_ms ||
                send_session(tracker, LP0_CODEC_LINK_PROBE, NULL, 0, now_ms, LP0_TRACKER_PROBE_TX) != 0) {
                visit_lost(tracker);
                return;
            }
            tracker->probes++;
        }
        return;
    case LP0_TRACKER_READY_RX:
        if (now_ms >= tracker->window_end_ms) {
            /* No READY: probe again after a short, uneven pause. */
            uint8_t jitter = 0;
            tracker->port.random(tracker->port.context, &jitter, 1);
            tracker->ready_at_ms = now_ms + CONFIG_LP0_RX_SETUP_MARGIN_MS + jitter % 31;
            tracker->phase = LP0_TRACKER_PROBE_WAIT;
        }
        return;
    case LP0_TRACKER_DATA_WAIT:
        if (now_ms >= tracker->next_data_ms) {
            send_data(tracker, now_ms);
        }
        return;
    case LP0_TRACKER_RECEIPT_RX:
        if (now_ms >= tracker->window_end_ms) {
            uint8_t request[LP0_CODEC_RECEIPT_REQUEST_SIZE];
            size_t request_bytes = 0;
            if (tracker->receipt_requests >= RECEIPT_REQUESTS_MAX) {
                window_unanswered(tracker, now_ms);
                return;
            }
            tracker->receipt_requests++;
            if (lp0_codec_receipt_request_encode(tracker->window, tracker->slots, request, sizeof(request),
                                                 &request_bytes) != 0 ||
                send_session(tracker, LP0_CODEC_RECEIPT_REQUEST, request, request_bytes, now_ms,
                             LP0_TRACKER_REQUEST_TX) != 0) {
                visit_lost(tracker);
            }
        }
        return;
    case LP0_TRACKER_FINISH_RX:
        if (now_ms < tracker->window_end_ms) {
            return;
        }
        if (tracker->attempts >= FINISH_ATTEMPTS_MAX) {
            visit_lost(tracker);
            return;
        }
        tracker->ready_at_ms = now_ms + CONFIG_LP0_RX_SETUP_MARGIN_MS;
        tracker->phase = LP0_TRACKER_FINISH_WAIT;
        return;
    case LP0_TRACKER_FINISH_WAIT:
        if (now_ms >= tracker->ready_at_ms) {
            tracker->attempts++;
            if (send_session(tracker, LP0_CODEC_FINISH, &tracker->completion, 1, now_ms, LP0_TRACKER_FINISH_TX) != 0) {
                visit_lost(tracker);
            }
        }
        return;
    case LP0_TRACKER_DISCOVER_TX:
    case LP0_TRACKER_SELECT_TX:
    case LP0_TRACKER_PROBE_TX:
    case LP0_TRACKER_DATA_TX:
    case LP0_TRACKER_REQUEST_TX:
    case LP0_TRACKER_FINISH_TX:
        /* The radio never reported the end of a transmission. */
        if (now_ms >= tracker->tx_started_ms + TX_WATCHDOG_MS) {
            if (tracker->in_session) {
                visit_lost(tracker);
            } else {
                go_idle(tracker);
            }
        }
        return;
    default:
        return;
    }
}
