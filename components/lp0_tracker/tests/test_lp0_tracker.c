/*
 * Host tests of the LP0 test tracker: whole visits between the tracker logic and the
 * station logic of this repository, over a radio made of a few variables.
 * Every key, address, EUI and frame here is made up.
 */

#include <stdio.h>
#include <string.h>

#include "lp0_station_core.h"
#include "lp0_tracker_core.h"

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

/* ---- the air between the two ---- */

#define AIRTIME_MS 60
#define STEP_MS    5

typedef struct {
    lp0_station_phy_t listen_phy;
    bool listening;
    lp0_station_phy_t tx_phy;
    uint8_t tx_frame[255];
    size_t tx_length;
    int64_t tx_at_ms;
    bool tx_pending;
    int transmits;
    uint16_t counter;
    uint8_t random_seed;
} radio_t;

static radio_t s_tracker_radio, s_station_radio;
static lp0_tracker_t s_tracker;
static lp0_station_t s_station;
static int64_t s_now;

/* What the test does to the air: drop the n-th frame of a kind, counted from 1. */
static struct {
    int drop_station_frame; /* the n-th frame the station sends */
    int drop_tracker_frame; /* the n-th frame the tracker sends */
    int station_frames;
    int tracker_frames;
    uint16_t longest_preamble;
} s_air;

static void radio_listen(void *context, const lp0_station_phy_t *phy)
{
    radio_t *radio = context;
    radio->listen_phy = *phy;
    radio->listening = true;
}

static void radio_transmit(void *context, const lp0_station_phy_t *phy, const uint8_t *frame, size_t length,
                           int64_t at_ms)
{
    radio_t *radio = context;
    CHECK(!radio->tx_pending);
    CHECK(at_ms >= s_now);
    radio->tx_phy = *phy;
    memcpy(radio->tx_frame, frame, length);
    radio->tx_length = length;
    radio->tx_at_ms = at_ms;
    radio->tx_pending = true;
    radio->listening = false;
    radio->transmits++;
}

static void radio_random(void *context, uint8_t *bytes, size_t length)
{
    radio_t *radio = context;
    for (size_t i = 0; i < length; i++) {
        bytes[i] = ++radio->random_seed;
    }
}

static bool radio_next_counter(void *context, uint16_t *counter)
{
    radio_t *radio = context;
    *counter = ++radio->counter;
    return true;
}

/* A receiver hears a frame when it listens on the sender's frequency and modulation, and
   for the polarity the sender used. */
static bool hears(const radio_t *receiver, const lp0_station_phy_t *sent)
{
    return receiver->listening && receiver->listen_phy.frequency_hz == sent->frequency_hz &&
           receiver->listen_phy.spreading_factor == sent->spreading_factor &&
           receiver->listen_phy.bandwidth_khz == sent->bandwidth_khz &&
           receiver->listen_phy.coding_rate == sent->coding_rate && receiver->listen_phy.iq_inverted == sent->iq_inverted;
}

/* ---- the station's storage and the tracker's frames ---- */

static struct {
    uint8_t stored[16][255];
    size_t stored_bytes[16];
    lp0_station_frame_t stored_meta[16];
    int stores;
    int store_fails_from; /* the n-th store and all after it fail; 0 for none */
    int store_calls;
} s_storage;

static bool station_store(void *context, const lp0_station_frame_t *frame)
{
    (void)context;
    s_storage.store_calls++;
    if ((s_storage.store_fails_from != 0 && s_storage.store_calls >= s_storage.store_fails_from) || s_storage.stores >= 16) {
        return false;
    }
    memcpy(s_storage.stored[s_storage.stores], frame->inner, frame->length);
    s_storage.stored_bytes[s_storage.stores] = frame->length;
    s_storage.stored_meta[s_storage.stores] = *frame;
    s_storage.stores++;
    return true;
}

static bool station_storage_ready(void *context)
{
    (void)context;
    return true;
}

/* The tracker's frames to offload: made up, shaped like LoRaWAN uplinks. */
static struct {
    uint8_t frames[12][255];
    uint8_t lengths[12];
    int count;
    int given;          /* frames handed out in windows so far */
    int confirmed;
    uint8_t last_saved; /* the mask of the last settled window */
    int settled;
} s_source;

static void add_frame(uint8_t length, uint8_t seed)
{
    uint8_t *frame = s_source.frames[s_source.count];
    for (int i = 0; i < length; i++) {
        frame[i] = (uint8_t)(seed + i * 3);
    }
    frame[0] = 0x40;
    s_source.lengths[s_source.count++] = length;
}

static uint8_t tracker_window(void *context, uint8_t frames[LP0_CODEC_WINDOW_MAX][LP0_CODEC_INNER_MAX],
                              uint8_t lengths[LP0_CODEC_WINDOW_MAX])
{
    (void)context;
    uint8_t slots = 0;
    while (slots < LP0_CODEC_WINDOW_MAX && s_source.given < s_source.count) {
        memcpy(frames[slots], s_source.frames[s_source.given], s_source.lengths[s_source.given]);
        lengths[slots++] = s_source.lengths[s_source.given++];
    }
    return slots;
}

static void tracker_settled(void *context, uint8_t slots, uint8_t saved)
{
    (void)context;
    s_source.settled++;
    s_source.last_saved = saved;
    for (uint8_t slot = 0; slot < slots; slot++) {
        if (saved & (1u << slot)) {
            s_source.confirmed++;
        }
    }
}

/* ---- the cluster ---- */

static const uint8_t CLUSTER_KEY[16] = {0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37,
                                        0x38, 0x39, 0x3a, 0x3b, 0x3c, 0x3d, 0x3e, 0x3f};
static const uint8_t TRACKER_ADDRESS[4] = {0x0A, 0x0B, 0x0C, 0x0D};
static const uint8_t TRACKER_EUI[8] = {0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7};
static const uint8_t STATION_EUI[8] = {0x01, 0x23, 0x45, 0xFF, 0xFE, 0x67, 0x89, 0xAB};
#define STATION_ID   1
#define STATIONS     3
#define DISCOVERY_HZ 869150000u

static struct lp0_settings_snapshot settings_of(uint8_t role)
{
    struct lp0_settings_snapshot settings = {
        .node = {role, role == 2 ? STATION_ID : 0, STATIONS, 1, 0},
        .radio = {7, LR11XX_RADIO_LORA_BW_250, 1, 0},
        .lr_region = SMTC_MODEM_REGION_EU_868,
        .tx_hz = DISCOVERY_HZ,
        .rx_hz = DISCOVERY_HZ,
    };
    memcpy(settings.eui, role == 2 ? STATION_EUI : TRACKER_EUI, 8);
    memcpy(settings.link.key, CLUSTER_KEY, 16);
    if (role == 1) {
        memcpy(settings.link.address, TRACKER_ADDRESS, 4);
    }
    return settings;
}

static const lp0_station_port_t STATION_PORT = {
    .context = &s_station_radio,
    .listen = radio_listen, .transmit = radio_transmit, .store = station_store,
    .storage_ready = station_storage_ready, .random = radio_random, .next_counter = radio_next_counter,
};
static const lp0_tracker_port_t TRACKER_PORT = {
    .context = &s_tracker_radio,
    .listen = radio_listen, .transmit = radio_transmit, .random = radio_random,
    .next_counter = radio_next_counter, .window = tracker_window, .settled = tracker_settled,
};

static void reset(void)
{
    memset(&s_tracker_radio, 0, sizeof(s_tracker_radio));
    memset(&s_station_radio, 0, sizeof(s_station_radio));
    memset(&s_air, 0, sizeof(s_air));
    memset(&s_storage, 0, sizeof(s_storage));
    memset(&s_source, 0, sizeof(s_source));
    s_tracker_radio.counter = 10;
    s_station_radio.counter = 100;
    s_station_radio.random_seed = 0x80;
    s_now = 1000;
    const struct lp0_settings_snapshot station = settings_of(2);
    const struct lp0_settings_snapshot tracker = settings_of(1);
    CHECK(lp0_station_start(&s_station, &station, &STATION_PORT, s_now) == 0);
    CHECK(lp0_tracker_start(&s_tracker, &tracker, &TRACKER_PORT, s_now) == 0);
}

/* One step of time: frames that are due go over the air, then both sides look at the clock. */
static void step(void)
{
    s_now += STEP_MS;
    if (s_tracker_radio.tx_pending && s_now >= s_tracker_radio.tx_at_ms + AIRTIME_MS) {
        s_tracker_radio.tx_pending = false;
        s_air.tracker_frames++;
        if (s_tracker_radio.tx_phy.preamble_symbols > s_air.longest_preamble) {
            s_air.longest_preamble = s_tracker_radio.tx_phy.preamble_symbols;
        }
        const bool heard = hears(&s_station_radio, &s_tracker_radio.tx_phy) &&
                           s_air.tracker_frames != s_air.drop_tracker_frame;
        lp0_tracker_on_tx_done(&s_tracker, s_now);
        if (heard) {
            lp0_station_on_frame(&s_station, s_tracker_radio.tx_frame, s_tracker_radio.tx_length, s_now, -80, 9);
        }
    }
    if (s_station_radio.tx_pending && s_now >= s_station_radio.tx_at_ms + AIRTIME_MS) {
        s_station_radio.tx_pending = false;
        s_air.station_frames++;
        const bool heard = hears(&s_tracker_radio, &s_station_radio.tx_phy) &&
                           s_air.station_frames != s_air.drop_station_frame;
        lp0_station_on_tx_done(&s_station, s_now);
        if (heard) {
            lp0_tracker_on_frame(&s_tracker, s_station_radio.tx_frame, s_station_radio.tx_length, s_now, -80);
        }
    }
    lp0_tracker_on_tick(&s_tracker, s_now);
    lp0_station_on_tick(&s_station, s_now);
}

/* Run until the tracker is idle again, for at most `seconds`. Returns false when it never was. */
static bool run_visit(int seconds)
{
    const int64_t until = s_now + seconds * 1000;
    while (s_now < until) {
        step();
        if (s_tracker.phase == LP0_TRACKER_IDLE) {
            return true;
        }
    }
    return false;
}

static bool stored_equals_source(int stored, int source)
{
    return s_storage.stored_bytes[stored] == s_source.lengths[source] &&
           memcmp(s_storage.stored[stored], s_source.frames[source], s_source.lengths[source]) == 0;
}

/* ---- the tests ---- */

static void test_a_whole_offload(void)
{
    reset();
    /* Seven frames: a window of five and one of two. The third needs two fragments. */
    for (uint8_t i = 0; i < 7; i++) {
        add_frame(i == 2 ? 240 : (uint8_t)(40 + i), (uint8_t)(0x10 * (i + 1)));
    }
    CHECK(lp0_tracker_visit(&s_tracker, s_now));
    CHECK(!lp0_tracker_visit(&s_tracker, s_now)); /* one visit at a time */
    CHECK(s_tracker.phase == LP0_TRACKER_DISCOVER_TX);
    /* The DISCOVER: standard polarity, and the long preamble that wakes a sleeping station. */
    CHECK(!s_tracker_radio.tx_phy.iq_inverted && s_tracker_radio.tx_phy.frequency_hz == DISCOVERY_HZ);
    CHECK(s_tracker_radio.tx_phy.preamble_symbols == 511);
    CHECK(s_tracker_radio.tx_frame[0] == 0x42 && s_tracker_radio.tx_frame[1] == 0x69);
    CHECK(s_tracker_radio.tx_frame[2] == 0x0D && s_tracker_radio.tx_frame[5] == 0x0A); /* the address, low byte first */
    CHECK(s_tracker_radio.tx_frame[6] == LP0_CODEC_DISCOVERY_PORT);

    CHECK(run_visit(120));
    CHECK(s_tracker.counters.discovers == 1 && s_tracker.counters.visits_opened == 1);
    CHECK(s_tracker.counters.visits_complete == 1 && s_tracker.counters.visits_partial == 0);
    CHECK(s_tracker.counters.visits_lost == 0);
    CHECK(s_tracker.counters.frames_sent == 7 && s_tracker.counters.frames_confirmed == 7);
    CHECK(s_source.settled == 2 && s_source.confirmed == 7 && s_source.last_saved == 0x03);
    /* The station has every frame once, byte for byte, in order, under the tracker's EUI. */
    CHECK(s_storage.stores == 7);
    for (int i = 0; i < 7 && i < s_storage.stores; i++) {
        CHECK(stored_equals_source(i, i));
        CHECK(memcmp(s_storage.stored_meta[i].source_eui, TRACKER_EUI, 8) == 0);
        CHECK(s_storage.stored_meta[i].window == (i < 5 ? 1 : 2) && s_storage.stored_meta[i].slot == (i < 5 ? i : i - 5));
    }
    CHECK(s_station.counters.visits_opened == 1 && s_station.counters.visits_finished == 1);
    CHECK(s_station.counters.frames_saved == 7 && s_station.counters.visits_lost == 0);
    /* Only the DISCOVER had the long preamble. */
    CHECK(s_air.longest_preamble == 511 && s_tracker_radio.tx_phy.preamble_symbols < 511);
    /* On the offload channel the tracker sends standard and the station inverted. */
    CHECK(s_tracker_radio.tx_phy.frequency_hz == 863501000 && !s_tracker_radio.tx_phy.iq_inverted);
    CHECK(s_station_radio.tx_phy.frequency_hz == 863501000 && s_station_radio.tx_phy.iq_inverted);
    /* Between visits the tracker is back on the discovery channel. */
    CHECK(s_tracker_radio.listen_phy.frequency_hz == DISCOVERY_HZ && s_tracker_radio.listen_phy.iq_inverted);

    /* A second visit with nothing new to offload ends complete, with no DATA. The station
       first waits out the time in which it would acknowledge a repeated FINISH. */
    while (s_station.phase != LP0_STATION_LISTENING && s_now < 300000) {
        step();
    }
    CHECK(s_station.phase == LP0_STATION_LISTENING);
    const int sent_before = s_tracker_radio.transmits;
    CHECK(lp0_tracker_visit(&s_tracker, s_now));
    CHECK(run_visit(60));
    CHECK(s_tracker.counters.visits_complete == 2 && s_storage.stores == 7);
    CHECK(s_tracker_radio.transmits - sent_before == 4); /* DISCOVER, SELECT, PROBE, FINISH */
}

static void test_no_station(void)
{
    reset();
    add_frame(40, 1);
    /* A tracker of another cluster: the station stays silent. */
    struct lp0_settings_snapshot other = settings_of(1);
    other.link.key[0] ^= 0xFF;
    CHECK(lp0_tracker_start(&s_tracker, &other, &TRACKER_PORT, s_now) == 0);
    CHECK(lp0_tracker_visit(&s_tracker, s_now));
    CHECK(run_visit(30));
    CHECK(s_tracker.counters.unanswered == 1 && s_tracker.counters.visits_opened == 0);
    CHECK(s_station_radio.transmits == 0 && s_storage.stores == 0 && s_source.given == 0);
    /* It may try again. */
    CHECK(lp0_tracker_visit(&s_tracker, s_now));
}

static void test_lost_frames_are_repaired(void)
{
    /* A DATA frame is lost: the receipt shows the gap and the tracker sends it again. */
    reset();
    for (uint8_t i = 0; i < 3; i++) {
        add_frame((uint8_t)(50 + i), (uint8_t)(0x21 * (i + 1)));
    }
    s_air.drop_tracker_frame = 5; /* DISCOVER, SELECT, PROBE, DATA 0, then DATA 1 */
    CHECK(lp0_tracker_visit(&s_tracker, s_now));
    CHECK(run_visit(120));
    CHECK(s_tracker.counters.visits_complete == 1 && s_tracker.counters.frames_confirmed == 3);
    CHECK(s_storage.stores == 3 && s_source.settled == 1 && s_source.last_saved == 0x07);
    /* Stored in the order they arrived: 0, 2, then the repaired 1. */
    CHECK(stored_equals_source(0, 0) && stored_equals_source(1, 2) && stored_equals_source(2, 1));

    /* A receipt is lost: the tracker asks for it again, and nothing is stored twice. */
    reset();
    add_frame(60, 0x31);
    add_frame(61, 0x32);
    s_air.drop_station_frame = 4; /* OFFER, ACCEPT, READY, then the receipt */
    CHECK(lp0_tracker_visit(&s_tracker, s_now));
    CHECK(run_visit(180));
    CHECK(s_tracker.counters.visits_complete == 1 && s_tracker.counters.frames_confirmed == 2);
    CHECK(s_storage.stores == 2 && s_tracker.receipt_requests == 1);

    /* The READY is lost: the tracker probes again. */
    reset();
    add_frame(60, 0x41);
    s_air.drop_station_frame = 3;
    CHECK(lp0_tracker_visit(&s_tracker, s_now));
    CHECK(run_visit(120));
    CHECK(s_tracker.counters.visits_complete == 1 && s_tracker.probes == 2 && s_storage.stores == 1);

    /* The FINISH_ACK is lost: the tracker says FINISH again. */
    reset();
    add_frame(60, 0x51);
    s_air.drop_station_frame = 5; /* OFFER, ACCEPT, READY, receipt, then FINISH_ACK */
    CHECK(lp0_tracker_visit(&s_tracker, s_now));
    CHECK(run_visit(120));
    CHECK(s_tracker.counters.visits_complete == 1 && s_tracker.attempts == 2);
    CHECK(s_station.counters.visits_finished == 1);
}

static void test_what_the_station_did_not_store_stays(void)
{
    reset();
    for (uint8_t i = 0; i < 3; i++) {
        add_frame((uint8_t)(50 + i), (uint8_t)(0x61 + i));
    }
    s_storage.store_fails_from = 2; /* the station's storage takes one frame and then no more */
    CHECK(lp0_tracker_visit(&s_tracker, s_now));
    CHECK(run_visit(120));
    /* The receipt says stop: only the first frame is confirmed, and the visit ends as partial. */
    CHECK(s_source.settled == 1 && s_source.last_saved == 0x01 && s_source.confirmed == 1);
    CHECK(s_tracker.counters.visits_partial == 1 && s_tracker.counters.visits_complete == 0);
    CHECK(s_tracker.counters.frames_confirmed == 1 && s_storage.stores == 1);
}

static void test_a_station_that_goes_away(void)
{
    /* The station answers the DISCOVER and is never heard again. */
    reset();
    add_frame(60, 0x71);
    s_air.drop_station_frame = 2; /* the ACCEPT */
    CHECK(lp0_tracker_visit(&s_tracker, s_now));
    CHECK(run_visit(60));
    CHECK(s_tracker.counters.unanswered == 1 && s_tracker.counters.visits_opened == 0 && s_source.given == 0);

    /* It accepts, and then every probe goes unanswered. */
    reset();
    add_frame(60, 0x72);
    CHECK(lp0_tracker_visit(&s_tracker, s_now));
    while (s_tracker.phase != LP0_TRACKER_SWITCH_WAIT && s_now < 60000) {
        step();
    }
    CHECK(s_tracker.phase == LP0_TRACKER_SWITCH_WAIT);
    const struct lp0_settings_snapshot station = settings_of(2);
    CHECK(lp0_station_start(&s_station, &station, &STATION_PORT, s_now) == 0); /* the station restarts */
    CHECK(run_visit(120));
    CHECK(s_tracker.counters.visits_lost == 1 && s_tracker.probes == 3 && s_source.given == 0);
}

static void test_settings_are_checked(void)
{
    lp0_tracker_t tracker;
    struct lp0_settings_snapshot settings = settings_of(1);
    CHECK(lp0_tracker_start(&tracker, &settings, &TRACKER_PORT, 0) == 0);
    settings.node[0] = 2; /* a station's settings */
    CHECK(lp0_tracker_start(&tracker, &settings, &TRACKER_PORT, 0) != 0);
    settings = settings_of(1);
    memset(settings.eui, 0, 8);
    CHECK(lp0_tracker_start(&tracker, &settings, &TRACKER_PORT, 0) != 0);
    settings = settings_of(1);
    settings.radio[0] = 13; /* no such spreading factor */
    CHECK(lp0_tracker_start(&tracker, &settings, &TRACKER_PORT, 0) != 0);
}

int main(void)
{
    test_a_whole_offload();
    test_no_station();
    test_lost_frames_are_repaired();
    test_what_the_station_did_not_store_stays();
    test_a_station_that_goes_away();
    test_settings_are_checked();
    printf("%d checks, %d failures\n", s_checks, s_failures);
    return s_failures == 0 ? 0 : 1;
}
