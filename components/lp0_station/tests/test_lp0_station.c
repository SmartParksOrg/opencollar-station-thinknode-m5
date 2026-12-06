/*
 * Host tests of the LP0 station: whole visits against a tracker made of the same codec.
 * Every key, address, EUI and frame here is made up.
 */

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "lp0_station_core.h"
#include "lp0_timing.h"

static int s_checks;
static int s_failures;

#define CHECK(condition)                                                \
    do {                                                                \
        s_checks++;                                                     \
        if (!(condition)) {                                             \
            s_failures++;                                               \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        }                                                               \
    } while (0)

/* ---- the platform under the station ---- */

static struct {
    lp0_station_phy_t listen_phy;
    int listens;
    lp0_station_phy_t tx_phy;
    uint8_t tx_frame[255];
    size_t tx_length;
    int64_t tx_at_ms;
    int transmits;
    uint8_t stored[16][255];
    lp0_station_frame_t stored_meta[16];
    int stores;
    bool store_works;
    bool storage_ready;
    uint16_t counter;
    uint8_t random_seed;
} s_port;

static void port_listen(void *context, const lp0_station_phy_t *phy)
{
    (void)context;
    s_port.listen_phy = *phy;
    s_port.listens++;
}

static void port_transmit(void *context, const lp0_station_phy_t *phy, const uint8_t *frame, size_t length, int64_t at_ms)
{
    (void)context;
    s_port.tx_phy = *phy;
    memcpy(s_port.tx_frame, frame, length);
    s_port.tx_length = length;
    s_port.tx_at_ms = at_ms;
    s_port.transmits++;
}

static bool port_store(void *context, const lp0_station_frame_t *frame)
{
    (void)context;
    if (!s_port.store_works || s_port.stores >= 16) {
        return false;
    }
    memcpy(s_port.stored[s_port.stores], frame->inner, frame->length);
    s_port.stored_meta[s_port.stores] = *frame;
    s_port.stores++;
    return true;
}

static bool port_storage_ready(void *context)
{
    (void)context;
    return s_port.storage_ready;
}

static void port_random(void *context, uint8_t *bytes, size_t length)
{
    (void)context;
    for (size_t i = 0; i < length; i++) {
        bytes[i] = ++s_port.random_seed;
    }
}

static bool port_next_counter(void *context, uint16_t *counter)
{
    (void)context;
    *counter = ++s_port.counter;
    return true;
}

static const lp0_station_port_t PORT = {
    .listen = port_listen, .transmit = port_transmit, .store = port_store,
    .storage_ready = port_storage_ready, .random = port_random, .next_counter = port_next_counter,
};

/* ---- the cluster, the station and the tracker ---- */

static const uint8_t CLUSTER_KEY[16] = {0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37,
                                        0x38, 0x39, 0x3a, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f};
static const uint8_t TRACKER_ADDRESS[4] = {0x0A, 0x0B, 0x0C, 0x0D};
static const uint8_t TRACKER_EUI[8] = {0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7};
static const uint8_t STATION_EUI[8] = {0x01, 0x23, 0x45, 0xFF, 0xFE, 0x67, 0x89, 0xAB};
#define STATION_ID 1
#define STATIONS 3
#define DISCOVERY_HZ 869150000u
#define RESPONSE_WINDOW_MS 3000u

static struct lp0_settings_snapshot station_settings(void)
{
    struct lp0_settings_snapshot settings = {
        .node = {2, STATION_ID, STATIONS, 1, 0},
        .radio = {7, LR11XX_RADIO_LORA_BW_250, 1, 0},
        .lr_region = SMTC_MODEM_REGION_EU_868,
        .tx_hz = DISCOVERY_HZ,
        .rx_hz = DISCOVERY_HZ,
    };
    memcpy(settings.eui, STATION_EUI, 8);
    memcpy(settings.link.key, CLUSTER_KEY, 16);
    return settings;
}

static lp0_station_t s_station;
static int64_t s_now;

/* The tracker's side of one visit. */
static struct {
    struct lp0_link_key link;
    struct lp0_codec_discovery discover, offer, select, accept;
    struct lp0_codec_session session;
    uint16_t counter;
} s_tracker;

static void reset(void)
{
    memset(&s_port, 0, sizeof(s_port));
    s_port.store_works = true;
    s_port.storage_ready = true;
    s_port.counter = 100;
    memset(&s_tracker, 0, sizeof(s_tracker));
    memcpy(s_tracker.link.key, CLUSTER_KEY, 16);
    memcpy(s_tracker.link.address, TRACKER_ADDRESS, 4);
    s_tracker.counter = 10;
    s_now = 1000;
    const struct lp0_settings_snapshot settings = station_settings();
    CHECK(lp0_station_start(&s_station, &settings, &PORT, s_now) == 0);
}

static size_t with_header(uint8_t *frame, const uint8_t *body, size_t body_bytes)
{
    frame[0] = 0x42;
    frame[1] = 0x69;
    for (int i = 0; i < 4; i++) {
        frame[2 + i] = TRACKER_ADDRESS[3 - i];
    }
    frame[6] = LP0_CODEC_DISCOVERY_PORT;
    frame[7] = (uint8_t)body_bytes;
    memcpy(frame + 8, body, body_bytes);
    return 8 + body_bytes;
}

static void station_hears(const uint8_t *frame, size_t length)
{
    lp0_station_on_frame(&s_station, frame, length, s_now, -80, 9);
}

/* The radio sends what the station asked for; time moves to the end of it. */
static void radio_sends(void)
{
    CHECK(s_port.tx_at_ms >= s_now);
    s_now = s_port.tx_at_ms + 40;
    lp0_station_on_tx_done(&s_station, s_now);
}

static void tracker_discovers(const struct lp0_link_key *link)
{
    s_tracker.discover = (struct lp0_codec_discovery){
        .kind = LP0_CODEC_DISCOVER,
        .counter = ++s_tracker.counter,
        .station_count = STATIONS,
        .response_window_ms = RESPONSE_WINDOW_MS,
        .capabilities = LP0_CODEC_CAP_FRAME_ACK | LP0_CODEC_CAP_WINDOW_ACK | LP0_CODEC_CAP_HANDOVER,
    };
    memcpy(s_tracker.discover.tracker_eui, TRACKER_EUI, 8);
    for (int i = 0; i < 16; i++) {
        s_tracker.discover.request[i] = (uint8_t)(0xC0 + i);
    }
    uint8_t body[LP0_CODEC_DISCOVER_SIZE], frame[255];
    size_t body_bytes = 0;
    CHECK(lp0_codec_discovery_encode(&s_tracker.discover, link, body, sizeof(body), &body_bytes) == 0);
    station_hears(frame, with_header(frame, body, body_bytes));
}

/* From DISCOVER to a session on the offload channel, with the station's READY received. */
static void open_visit(void)
{
    tracker_discovers(&s_tracker.link);
    CHECK(s_port.transmits == 1 && s_station.phase == LP0_STATION_OFFER_TX);
    CHECK(lp0_codec_discovery_decode(s_port.tx_frame + 8, s_port.tx_length - 8, &s_tracker.link, &s_tracker.discover,
                                     &s_tracker.offer) == 0);
    radio_sends();

    s_tracker.select = s_tracker.offer;
    s_tracker.select.kind = LP0_CODEC_SELECT;
    s_tracker.select.counter = ++s_tracker.counter;
    uint8_t body[LP0_CODEC_ACCEPT_SIZE], frame[255];
    size_t body_bytes = 0;
    CHECK(lp0_codec_discovery_encode(&s_tracker.select, &s_tracker.link, body, sizeof(body), &body_bytes) == 0);
    s_now += 100;
    station_hears(frame, with_header(frame, body, body_bytes));
    CHECK(s_port.transmits == 2 && s_station.phase == LP0_STATION_ACCEPT_TX);
    CHECK(lp0_codec_discovery_decode(s_port.tx_frame + 8, s_port.tx_length - 8, &s_tracker.link, &s_tracker.select,
                                     &s_tracker.accept) == 0);
    radio_sends();
    CHECK(lp0_codec_session_init(&s_tracker.select, &s_tracker.accept, &s_tracker.link, false, s_now, s_now + 600000,
                                 &s_tracker.session) == 0);

    s_now += LP0_HANDOVER_SWITCH_MS;
    lp0_station_on_tick(&s_station, s_now);

    uint8_t probe[255];
    size_t probe_bytes = 0;
    s_now += 1000;
    CHECK(lp0_codec_frame_encode(&s_tracker.session, LP0_CODEC_LINK_PROBE, NULL, 0, ++s_tracker.counter, s_now, probe,
                                 sizeof(probe), &probe_bytes) == 0);
    s_tracker.session.tx_counter = s_tracker.counter;
    station_hears(probe, probe_bytes);
    CHECK(s_port.transmits == 3 && s_station.phase == LP0_STATION_READY_TX);
    static struct lp0_codec_frame ready;
    CHECK(lp0_codec_frame_decode(&s_tracker.session, s_port.tx_frame, s_port.tx_length, LP0_CODEC_LINK_READY, NULL, 0,
                                 s_now, &ready) == 0);
    s_tracker.session.rx_counter = ready.counter;
    radio_sends();
}

/* One DATA fragment as a tracker builds it. Returns the frame's length. */
static size_t tracker_data(uint8_t *frame, uint16_t window, uint8_t slot, uint8_t slots, bool ack_req,
                           const uint8_t *inner, size_t inner_bytes, uint8_t fragment)
{
    const uint8_t fragments = inner_bytes > LP0_CODEC_FRAGMENT_MAX ? 2 : 1;
    const size_t offset = (size_t)fragment * LP0_CODEC_FRAGMENT_MAX;
    const size_t chunk = inner_bytes - offset < LP0_CODEC_FRAGMENT_MAX ? inner_bytes - offset : LP0_CODEC_FRAGMENT_MAX;
    uint8_t records[3 + LP0_CODEC_FRAGMENT_MAX];
    records[0] = fragment;
    records[1] = fragments;
    records[2] = (uint8_t)inner_bytes;
    memcpy(records + 3, inner + offset, chunk);
    const struct lp0_codec_window header = {
        .id = window, .slot = slot, .length = slots, .ack_req = ack_req && fragment + 1 == fragments};
    uint8_t body[LP0_CODEC_BODY_MAX];
    size_t body_bytes = 0, written = 0;
    CHECK(lp0_codec_window_data_encode(&header, records, 3 + chunk, body, sizeof(body), &body_bytes) == 0);
    CHECK(lp0_codec_frame_encode(&s_tracker.session, LP0_CODEC_DATA, body, body_bytes, ++s_tracker.counter, s_now, frame,
                                 255, &written) == 0);
    s_tracker.session.tx_counter = s_tracker.counter;
    return written;
}

/* A made-up inner frame: it looks like a LoRaWAN uplink and is never opened. */
static void make_inner(uint8_t *inner, size_t length, uint8_t seed)
{
    for (size_t i = 0; i < length; i++) {
        inner[i] = (uint8_t)(seed + i * 3);
    }
    inner[0] = 0x40;
}

static void tracker_sends_slot(uint16_t window, uint8_t slot, uint8_t slots, bool ack_req, const uint8_t *inner,
                               size_t inner_bytes)
{
    uint8_t frame[255];
    const uint8_t fragments = inner_bytes > LP0_CODEC_FRAGMENT_MAX ? 2 : 1;
    for (uint8_t fragment = 0; fragment < fragments; fragment++) {
        s_now += 1750;
        const size_t length = tracker_data(frame, window, slot, slots, ack_req, inner, inner_bytes, fragment);
        station_hears(frame, length);
    }
}

/* The station's receipt for a window, as the tracker reads it. */
static struct lp0_codec_receipt tracker_reads_receipt(uint16_t window, uint8_t slots)
{
    static struct lp0_codec_frame frame;
    const struct lp0_codec_frame_ref expected = {.window_id = window, .window_length = slots};
    CHECK(s_station.phase == LP0_STATION_RECEIPT_TX);
    CHECK(lp0_codec_frame_decode(&s_tracker.session, s_port.tx_frame, s_port.tx_length, LP0_CODEC_SAVE_ACK, &expected, 0,
                                 s_now, &frame) == 0);
    s_tracker.session.rx_counter = frame.counter;
    radio_sends();
    return frame.receipt;
}

/* ---- the tests ---- */

static void test_discovery_and_channel_switch(void)
{
    reset();
    CHECK(s_station.phase == LP0_STATION_LISTENING);
    CHECK(s_port.listen_phy.frequency_hz == DISCOVERY_HZ && s_port.listen_phy.spreading_factor == 7);
    CHECK(s_port.listen_phy.bandwidth_khz == 250 && !s_port.listen_phy.iq_inverted);

    const int64_t discover_done = s_now;
    tracker_discovers(&s_tracker.link);
    /* The OFFER goes out in this station's slot, counted from the end of the DISCOVER. */
    uint32_t airtime = 0, delay = 0;
    CHECK(lp0_airtime_ms(&s_station.params, false, LP0_CODEC_SELECTION_SIZE + 8, &airtime) == 0);
    CHECK(lp0_slot_delay_with_preparation_ms(RESPONSE_WINDOW_MS, STATION_ID, STATIONS, airtime, 150, &delay) == 0);
    CHECK(delay == 150 + STATION_ID * ((RESPONSE_WINDOW_MS - 150) / STATIONS) + 20);
    CHECK(s_port.tx_at_ms == discover_done + delay);
    CHECK(s_port.tx_phy.iq_inverted && s_port.tx_phy.frequency_hz == DISCOVERY_HZ && s_port.tx_phy.preamble_symbols == 8);
    CHECK(s_port.tx_frame[0] == 0x42 && s_port.tx_frame[1] == 0x69 && s_port.tx_frame[6] == LP0_CODEC_DISCOVERY_PORT);

    reset();
    open_visit();
    CHECK(s_tracker.offer.kind == LP0_CODEC_OFFER && s_tracker.offer.slot == STATION_ID);
    CHECK(memcmp(s_tracker.offer.station_eui, STATION_EUI, 8) == 0 && s_tracker.offer.session_id == 1);
    CHECK(s_tracker.accept.kind == LP0_CODEC_ACCEPT && s_tracker.accept.readiness == LP0_CODEC_READY);
    CHECK(s_tracker.accept.switch_delay_ms == LP0_HANDOVER_SWITCH_MS);
    /* Station 1 of 3 in EU868 at 250 kHz gets the second channel of the plan. */
    CHECK(s_tracker.accept.profile.frequency_hz == 863501000);
    CHECK(s_port.listen_phy.frequency_hz == 863501000 && !s_port.listen_phy.iq_inverted);
    CHECK(s_port.tx_phy.frequency_hz == 863501000 && s_port.tx_phy.iq_inverted);
    CHECK(s_station.counters.visits_opened == 1);
}

static void test_a_whole_offload(void)
{
    reset();
    open_visit();
    uint8_t first[23], second[250], third[40];
    make_inner(first, sizeof(first), 1);
    make_inner(second, sizeof(second), 2);
    make_inner(third, sizeof(third), 3);

    /* Window 1: three frames, the middle one in two fragments, a receipt asked with the last. */
    tracker_sends_slot(1, 0, 3, false, first, sizeof(first));
    CHECK(s_port.stores == 1 && s_port.transmits == 3); /* stored, no receipt yet */
    tracker_sends_slot(1, 1, 3, false, second, sizeof(second));
    tracker_sends_slot(1, 2, 3, true, third, sizeof(third));
    CHECK(s_port.stores == 3);
    /* Each inner frame is kept exactly as the tracker sent it. */
    CHECK(s_port.stored_meta[0].length == sizeof(first) && memcmp(s_port.stored[0], first, sizeof(first)) == 0);
    CHECK(s_port.stored_meta[1].length == sizeof(second) && memcmp(s_port.stored[1], second, sizeof(second)) == 0);
    CHECK(s_port.stored_meta[2].length == sizeof(third) && memcmp(s_port.stored[2], third, sizeof(third)) == 0);
    CHECK(memcmp(s_port.stored_meta[1].source_eui, TRACKER_EUI, 8) == 0);
    CHECK(s_port.stored_meta[1].session_id == 1 && s_port.stored_meta[1].window == 1 && s_port.stored_meta[1].slot == 1);
    CHECK(s_port.stored_meta[2].phy.frequency_hz == 863501000 && s_port.stored_meta[2].rssi_dbm == -80);
    struct lp0_codec_receipt receipt = tracker_reads_receipt(1, 3);
    CHECK(receipt.saved_slots == 0x07 && !receipt.stop);

    /* Window 2: one frame; then the receipt is asked once more. */
    tracker_sends_slot(2, 0, 1, true, third, sizeof(third));
    receipt = tracker_reads_receipt(2, 1);
    CHECK(receipt.saved_slots == 0x01 && s_port.stores == 4);
    uint8_t body[LP0_CODEC_RECEIPT_REQUEST_SIZE], frame[255];
    size_t body_bytes = 0, written = 0;
    s_now += 500;
    CHECK(lp0_codec_receipt_request_encode(2, 1, body, sizeof(body), &body_bytes) == 0);
    CHECK(lp0_codec_frame_encode(&s_tracker.session, LP0_CODEC_RECEIPT_REQUEST, body, body_bytes, ++s_tracker.counter,
                                 s_now, frame, sizeof(frame), &written) == 0);
    s_tracker.session.tx_counter = s_tracker.counter;
    station_hears(frame, written);
    receipt = tracker_reads_receipt(2, 1);
    CHECK(receipt.saved_slots == 0x01 && s_port.stores == 4);

    /* FINISH, acknowledged; a repeat is acknowledged again; then back to the discovery channel. */
    for (int repeat = 0; repeat < 2; repeat++) {
        const uint8_t completion = LP0_CODEC_COMPLETE;
        static struct lp0_codec_frame ack;
        s_now += 500;
        CHECK(lp0_codec_frame_encode(&s_tracker.session, LP0_CODEC_FINISH, &completion, 1, ++s_tracker.counter, s_now,
                                     frame, sizeof(frame), &written) == 0);
        s_tracker.session.tx_counter = s_tracker.counter;
        station_hears(frame, written);
        CHECK(s_station.phase == LP0_STATION_FINISH_ACK_TX);
        CHECK(lp0_codec_frame_decode(&s_tracker.session, s_port.tx_frame, s_port.tx_length, LP0_CODEC_FINISH_ACK, NULL,
                                     completion, s_now, &ack) == 0);
        s_tracker.session.rx_counter = ack.counter;
        radio_sends();
        CHECK(s_station.phase == LP0_STATION_TERMINAL);
    }
    CHECK(s_station.counters.visits_finished == 1 && s_station.counters.frames_saved == 4);
    s_now += 60000;
    lp0_station_on_tick(&s_station, s_now);
    CHECK(s_station.phase == LP0_STATION_LISTENING && s_port.listen_phy.frequency_hz == DISCOVERY_HZ);

    /* The next visit gets another session id and another challenge. */
    const uint32_t first_session = s_tracker.offer.session_id;
    uint8_t first_nonce[16];
    memcpy(first_nonce, s_tracker.offer.station_nonce, 16);
    s_port.transmits = 0;
    open_visit();
    CHECK(s_tracker.offer.session_id == first_session + 1);
    CHECK(memcmp(first_nonce, s_tracker.offer.station_nonce, 16) != 0);
}

static void test_no_receipt_for_a_frame_that_is_not_stored(void)
{
    reset();
    open_visit();
    uint8_t first[30], second[30];
    make_inner(first, sizeof(first), 7);
    make_inner(second, sizeof(second), 8);
    tracker_sends_slot(1, 0, 2, false, first, sizeof(first));
    s_port.store_works = false; /* the flash is full, or did not keep the record */
    tracker_sends_slot(1, 1, 2, true, second, sizeof(second));
    const struct lp0_codec_receipt receipt = tracker_reads_receipt(1, 2);
    CHECK(receipt.saved_slots == 0x01); /* only the frame that is really stored */
    CHECK(receipt.stop);                /* and the tracker is told to stop */
    CHECK(s_station.counters.frames_saved == 1 && s_station.counters.frames_not_saved == 1);
}

static void test_what_is_refused(void)
{
    reset();
    open_visit();
    uint8_t inner[30], frame[255], copy[255];
    make_inner(inner, sizeof(inner), 9);

    /* One flipped bit: not admitted, not stored. */
    s_now += 1750;
    size_t length = tracker_data(frame, 1, 0, 2, false, inner, sizeof(inner), 0);
    memcpy(copy, frame, length);
    copy[25] ^= 0x04;
    station_hears(copy, length);
    CHECK(s_port.stores == 0);
    station_hears(frame, length);
    CHECK(s_port.stores == 1);
    /* The same radio frame again: its counter was used, so it is refused. */
    station_hears(frame, length);
    CHECK(s_port.stores == 1);
    /* The tracker sends the slot again with a new counter: taken, but stored only once. */
    s_now += 1750;
    length = tracker_data(frame, 1, 0, 2, false, inner, sizeof(inner), 0);
    station_hears(frame, length);
    CHECK(s_port.stores == 1);
    /* Another frame in a slot that is taken is refused. */
    inner[10] ^= 0xFF;
    s_now += 1750;
    length = tracker_data(frame, 1, 0, 2, false, inner, sizeof(inner), 0);
    const uint32_t rejected = s_station.counters.rejected;
    station_hears(frame, length);
    CHECK(s_port.stores == 1 && s_station.counters.rejected == rejected + 1);
    /* A window that skips one is refused. */
    s_now += 1750;
    length = tracker_data(frame, 3, 0, 1, true, inner, sizeof(inner), 0);
    station_hears(frame, length);
    CHECK(s_port.stores == 1 && s_station.phase == LP0_STATION_RECEIVING);

    /* A DISCOVER under another cluster key gets no answer. */
    reset();
    struct lp0_link_key other = s_tracker.link;
    other.key[0] ^= 0x01;
    tracker_discovers(&other);
    CHECK(s_port.transmits == 0 && s_station.phase == LP0_STATION_LISTENING);
    /* A station whose storage is full does not offer. */
    s_port.storage_ready = false;
    tracker_discovers(&s_tracker.link);
    CHECK(s_port.transmits == 0);
    /* Something that is no LP0 frame at all. */
    const uint8_t lorawan[20] = {0x40, 1, 2, 3, 4};
    station_hears(lorawan, sizeof(lorawan));
    CHECK(s_port.transmits == 0 && s_station.phase == LP0_STATION_LISTENING);
}

static void test_deadlines(void)
{
    /* No SELECT after the OFFER: back to listening when the tracker's window is over. */
    reset();
    tracker_discovers(&s_tracker.link);
    radio_sends();
    CHECK(s_station.phase == LP0_STATION_PENDING);
    lp0_station_on_tick(&s_station, s_now + 100);
    CHECK(s_station.phase == LP0_STATION_PENDING);
    lp0_station_on_tick(&s_station, s_now + 10000);
    CHECK(s_station.phase == LP0_STATION_LISTENING);

    /* The tracker chose another station. */
    reset();
    tracker_discovers(&s_tracker.link);
    CHECK(lp0_codec_discovery_decode(s_port.tx_frame + 8, s_port.tx_length - 8, &s_tracker.link, &s_tracker.discover,
                                     &s_tracker.offer) == 0);
    radio_sends();
    s_tracker.select = s_tracker.offer;
    s_tracker.select.kind = LP0_CODEC_SELECT;
    s_tracker.select.counter = ++s_tracker.counter;
    s_tracker.select.station_eui[7] ^= 0x01;
    uint8_t body[LP0_CODEC_ACCEPT_SIZE], frame[255];
    size_t body_bytes = 0;
    if (lp0_codec_discovery_encode(&s_tracker.select, &s_tracker.link, body, sizeof(body), &body_bytes) == 0) {
        station_hears(frame, with_header(frame, body, body_bytes));
    }
    CHECK(s_port.transmits == 1); /* no ACCEPT */

    /* A tracker that goes silent in a session: the station gives up and listens again. */
    reset();
    open_visit();
    CHECK(s_station.phase == LP0_STATION_LINK);
    lp0_station_on_tick(&s_station, s_now + 1000);
    CHECK(s_station.phase == LP0_STATION_LINK);
    lp0_station_on_tick(&s_station, s_now + 3600000);
    CHECK(s_station.phase == LP0_STATION_LISTENING && s_station.counters.visits_lost == 1);

    /* A radio that never reports the end of a transmission does not hold the station for ever. */
    reset();
    tracker_discovers(&s_tracker.link);
    CHECK(s_station.phase == LP0_STATION_OFFER_TX);
    lp0_station_on_tick(&s_station, s_port.tx_at_ms + 20000);
    CHECK(s_station.phase == LP0_STATION_LISTENING);
}

static void test_settings_are_checked(void)
{
    lp0_station_t station;
    struct lp0_settings_snapshot settings = station_settings();
    settings.node[0] = 1; /* a tracker */
    CHECK(lp0_station_start(&station, &settings, &PORT, 0) == -EINVAL);
    settings = station_settings();
    settings.node[1] = STATIONS; /* an id beyond the count */
    CHECK(lp0_station_start(&station, &settings, &PORT, 0) == -EINVAL);
    settings = station_settings();
    memset(settings.eui, 0, 8);
    CHECK(lp0_station_start(&station, &settings, &PORT, 0) == -EINVAL);
}

static void test_listen_cycle(void)
{
    reset();
    /* SF7 at 250 kHz: the wake preamble is 511 symbols of 0.512 ms, 261 ms. */
    uint16_t listen_ms = 0, sleep_ms = 0;
    CHECK(lp0_station_listen_cycle(&s_station, &listen_ms, &sleep_ms));
    CHECK(sleep_ms == 200 && listen_ms == 32);
    /* A whole cycle, with the radio's wake-up, ends inside one preamble ... */
    CHECK(listen_ms + sleep_ms + 15 < 261);
    /* ... and the radio stays awake to the end of a preamble it caught at its start. */
    CHECK(2 * listen_ms + sleep_ms >= 261);

    /* A slow PHY leaves no room: a symbol of SF12 at 125 kHz lasts 33 ms. */
    struct lp0_settings_snapshot settings = station_settings();
    settings.radio[0] = 12;
    settings.radio[1] = LR11XX_RADIO_LORA_BW_125;
    lp0_station_t slow;
    CHECK(lp0_station_start(&slow, &settings, &PORT, 0) == 0);
    CHECK(!lp0_station_listen_cycle(&slow, &listen_ms, &sleep_ms));
}

int main(void)
{
    test_discovery_and_channel_switch();
    test_a_whole_offload();
    test_no_receipt_for_a_frame_that_is_not_stored();
    test_what_is_refused();
    test_deadlines();
    test_settings_are_checked();
    test_listen_cycle();
    printf("%d checks, %d failures\n", s_checks, s_failures);
    return s_failures == 0 ? 0 : 1;
}
