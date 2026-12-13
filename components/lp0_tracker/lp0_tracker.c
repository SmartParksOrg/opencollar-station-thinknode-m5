/*
 * The LP0 tracker on the device, see lp0_tracker.h. Runs on unit A (docs/hardware/thinknode-m5.md).
 */

#include "lp0_tracker.h"

#include <string.h>

#include "bootloader_random.h"
#include "driver/temperature_sensor.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"

#include "board.h"
#include "capture.h"
#include "frame_log.h"
#include "lp0_station.h"
#include "lp0_tracker_core.h"
#include "timekeeping.h"
#include "tracker_log.h"
#include "tracker_messages.h"

static const char *TAG = "tracker";

/* The settings live in the `cfg` partition, beside those of the station. */
#define CONFIG_PARTITION "cfg"
#define NVS_NAMESPACE    "tracker"
#define NVS_SETTINGS     "settings"
#define NVS_ON           "on"
#define NVS_TX_END       "tx_end"

#define ROLE_TRACKER       1
/* Transmit counters are reserved in flash this many at a time, so a restart never reuses one. */
#define COUNTER_BLOCK      64u
/* A station acknowledges a repeated FINISH for a while and hears no DISCOVER meanwhile. */
#define VISIT_SECONDS_MIN  30u
/* The tracker waits for a fix as long as the receiver's search may take, and this much longer. */
#define FIX_MARGIN_MS      5000
/* The first status message waits this long after the mode starts, for the clock and the battery reading. */
#define FIRST_STATUS_MS    15000
/* The M5 has no type of its own among the OpenCollar devices: it reports as a RangerEdge. */
#define DEVICE_TYPE        0x55
/* The firmware version in a status report: that of the OpenCollar firmware whose messages the
   tracker sends, 8.0, so that a decoder reads them with the right layout. Not this firmware's own. */
#define REPORTED_FIRMWARE  0x80

static nvs_handle_t s_nvs;
static SemaphoreHandle_t s_lock;
static uint16_t (*s_battery_mv)(void);
static temperature_sensor_handle_t s_temperature;
static lp0_tracker_t s_tracker;
static tlog_t s_log;
static bool s_has_log;           /* false: the flash for it is taken, see frame_log_tracker_flash() */
static bool s_active;
static bool s_wanted;
static lp0_tracker_settings_t s_settings = {
    .status_seconds = 300,
    .position_seconds = 60,
    .visit_seconds = 60,
};
static uint16_t s_counter;
static uint16_t s_counter_end;
static int64_t s_next_status_ms;
static bool s_first_status_due;  /* the status message of the start has not been made yet */
static bool s_flash_failed;      /* a message was not kept, and no status message has said so yet */
static int64_t s_next_position_ms;
static int64_t s_next_visit_ms;
static const char *s_last_visit; /* how the last visit ended; NULL before the first */
static int64_t s_last_visit_ms;
static int64_t s_fix_asked_ms;   /* when the tracker asked the GNSS receiver for a fix; 0: it waits for none */
static int64_t s_fix_allowed_ms; /* how long it waits for that fix */
static bool s_visit_after_fix;   /* look for a station as soon as that fix is reported */
static uint8_t s_window_records[LP0_CODEC_WINDOW_MAX]; /* how many records each frame of the window holds */
static uint32_t s_window_ids[LP0_CODEC_WINDOW_MAX][TRACKER_FRAME_RECORDS]; /* and which ones, by their id in the log */
static uint32_t s_messages_confirmed;

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

/* ---- the messages ---- */

/* Whether the device knows what time it is: without it a message has no place in time (D120). */
static bool has_time(void)
{
    timekeeping_source_t source = TIMEKEEPING_NONE;
    timekeeping_now(&source);
    return source != TIMEKEEPING_NONE;
}

/* Keep a message in the log, for the tracker's stations and for a host. Returns whether it is kept. */
static bool queue_message(uint8_t port, const uint8_t message[TRACKER_MESSAGE_BYTES], const char *what)
{
    if (!has_time()) {
        ESP_LOGW(TAG, "no %s: the device does not know the time", what);
        return false;
    }
    tracker_record_t record = {.port = port, .unix_seconds = (uint32_t)timekeeping_now(NULL)};
    memcpy(record.message, message, TRACKER_MESSAGE_BYTES);
    const uint32_t overwritten = s_log.overwritten;
    if (tlog_append(&s_log, &record, NULL) != 0) {
        ESP_LOGE(TAG, "the flash did not keep a %s", what);
        s_flash_failed = true;
        return false;
    }
    if (s_log.overwritten != overwritten) {
        ESP_LOGW(TAG, "the log is full: %lu messages no station had made room for new ones",
                 (unsigned long)(s_log.overwritten - overwritten));
    }
    return true;
}

/* Why the chip last started, in the bits a collar uses for it. */
static uint8_t reset_bits(void)
{
    switch (esp_reset_reason()) {
    case ESP_RST_EXT:
        return 0x01;
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:
        return 0x02;
    case ESP_RST_SW:
        return 0x04;
    case ESP_RST_PANIC:
        return 0x08;
    default:
        return 0x00;
    }
}

static void queue_status(void)
{
    float celsius = 0;
    if (s_temperature == NULL || temperature_sensor_get_celsius(s_temperature, &celsius) != ESP_OK) {
        celsius = 0;
    }
    timekeeping_gnss_t gnss;
    timekeeping_gnss(&gnss);
    timekeeping_gnss_search_t search;
    timekeeping_gnss_search(&search);
    const tracker_health_t health = {
        .gnss_absent = gnss.state == TIMEKEEPING_GNSS_ABSENT,
        .gnss_fix_failed = search.hot_failures + search.cold_failures > 0,
        .battery_low = search.battery_low,
        .flash_failed = s_flash_failed,
    };
    const tracker_status_t status = {
        .reset = reset_bits(),
        .errors = tracker_status_errors(&health),
        .battery_mv = s_battery_mv != NULL ? s_battery_mv() : 0,
        .temperature_centi = (int16_t)(celsius * 100),
        .uptime_seconds = (uint32_t)(esp_timer_get_time() / 1000000),
        /* The M5 has no accelerometer: no acceleration at all, which no collar at rest reports. */
        .hardware_version = board_pcb_revision() == BOARD_PCB_V2_0 ? 0x20 : 0x10,
        .firmware_version = REPORTED_FIRMWARE,
        .type = DEVICE_TYPE,
    };
    uint8_t message[TRACKER_MESSAGE_BYTES];
    tracker_message_status(&status, message);
    if (queue_message(TRACKER_PORT_STATUS, message, "status message")) {
        /* This message carries the news of a failed write, if there was one. */
        s_flash_failed = false;
    }
}

/* The GNSS fix the tracker asked for, as a position message. */
static void queue_position(void)
{
    int32_t latitude = 0, longitude = 0;
    int64_t age = 0;
    if (!timekeeping_position(&latitude, &longitude, &age)) {
        return;
    }
    timekeeping_gnss_t gnss;
    timekeeping_gnss(&gnss);
    const int64_t now = timekeeping_now(NULL);
    uint8_t message[TRACKER_MESSAGE_BYTES];
    tracker_message_position((uint32_t)(now - age), latitude, longitude, gnss.accuracy_m, message);
    queue_message(TRACKER_PORT_POSITION, message, "position");
}

/* Wake the GNSS receiver for a new fix; the position is reported when it has one. */
static void ask_for_fix(int64_t now)
{
    /* The receiver says how long its search may take: a hot or a cold fix (timekeeping.h). */
    const uint32_t search_seconds = timekeeping_gnss_request_fix();
    if (search_seconds == 0) {
        ESP_LOGW(TAG, "the GNSS receiver looks for no fix now: no position this time");
        s_fix_asked_ms = 0;
        s_visit_after_fix = false;
        return;
    }
    /* A shorter position interval is the limit: the next asking then takes over. */
    const int64_t interval_ms = (int64_t)s_settings.position_seconds * 1000;
    s_fix_allowed_ms = (int64_t)search_seconds * 1000 + FIX_MARGIN_MS;
    if (interval_ms > 0 && interval_ms < s_fix_allowed_ms) {
        s_fix_allowed_ms = interval_ms;
    }
    s_fix_asked_ms = now;
}

/* A position goes out only after a fix from after the asking, as on a collar. */
static void follow_fix(int64_t now)
{
    if (s_fix_asked_ms == 0) {
        return;
    }
    int32_t latitude = 0, longitude = 0;
    int64_t age = 0;
    const bool has_fix = timekeeping_position(&latitude, &longitude, &age);
    const int64_t allowed_ms = s_fix_allowed_ms;
    switch (tracker_fix_check(s_fix_asked_ms, now, has_fix, age, allowed_ms)) {
    case TRACKER_FIX_NEW:
        queue_position();
        s_fix_asked_ms = 0;
        if (s_visit_after_fix) {
            s_visit_after_fix = false;
            s_next_visit_ms = now;
        }
        break;
    case TRACKER_FIX_NONE:
        ESP_LOGW(TAG, "no GNSS fix in %lld s: no position this time", (long long)(allowed_ms / 1000));
        s_fix_asked_ms = 0;
        s_visit_after_fix = false;
        break;
    case TRACKER_FIX_WAIT:
        break;
    }
}

/* ---- what the protocol logic needs from the device ---- */

static radio_profile_t radio_setting(const lp0_station_phy_t *phy)
{
    return (radio_profile_t){
        .name = "lp0_tracker",
        .mode = "lp0",
        .frequency_hz = phy->frequency_hz,
        .spreading_factor = phy->spreading_factor,
        .bandwidth_khz = phy->bandwidth_khz,
        .coding_rate = phy->coding_rate,
        .preamble_symbols = phy->preamble_symbols,
        .iq_inverted = phy->iq_inverted,
    };
}

static void port_listen(void *context, const lp0_station_phy_t *phy)
{
    const radio_profile_t setting = radio_setting(phy);
    ESP_ERROR_CHECK(radio_listen(&setting));
}

static void port_transmit(void *context, const lp0_station_phy_t *phy, const uint8_t *frame, size_t length, int64_t at_ms)
{
    const radio_profile_t setting = radio_setting(phy);
    ESP_ERROR_CHECK(radio_transmit(&setting, frame, length, at_ms * 1000));
}

static void port_random(void *context, uint8_t *bytes, size_t length)
{
    /* Without WiFi or Bluetooth running, the chip's random numbers need this source. */
    bootloader_random_enable();
    esp_fill_random(bytes, length);
    bootloader_random_disable();
}

static bool port_next_counter(void *context, uint16_t *counter)
{
    if (s_counter == s_counter_end) {
        /* Reserve the next block before using its first number. */
        const uint16_t end = (uint16_t)(s_counter_end + COUNTER_BLOCK);
        if (nvs_set_u16(s_nvs, NVS_TX_END, end) != ESP_OK || nvs_commit(s_nvs) != ESP_OK) {
            ESP_LOGE(TAG, "the transmit counter could not be reserved");
            return false;
        }
        s_counter_end = end;
    }
    *counter = s_counter++;
    return true;
}

/* The oldest messages as up to five LoRaWAN frames, each filled as a collar fills it. A frame's
   counter comes from the same row as the tracker's LP0 frames, as in the collar firmware. */
static uint8_t port_window(void *context, uint8_t frames[LP0_CODEC_WINDOW_MAX][LP0_CODEC_INNER_MAX],
                           uint8_t lengths[LP0_CODEC_WINDOW_MAX])
{
    tracker_keys_t keys;
    memcpy(keys.address, s_settings.address, sizeof(keys.address));
    memcpy(keys.network_key, s_settings.network_key, sizeof(keys.network_key));
    memcpy(keys.application_key, s_settings.application_key, sizeof(keys.application_key));
    uint8_t slots = 0;
    uint32_t after = 0;
    while (slots < LP0_CODEC_WINDOW_MAX) {
        /* The oldest messages no station has confirmed, in the order they were made. */
        tracker_record_t unconfirmed[TRACKER_FRAME_RECORDS];
        size_t records = 0;
        tlog_entry_t entry;
        while (records < TRACKER_FRAME_RECORDS && tlog_next_unconfirmed(&s_log, after, &entry) == 0) {
            unconfirmed[records] = entry.record;
            s_window_ids[slots][records] = entry.id;
            after = entry.id;
            records++;
        }
        uint8_t payload[TRACKER_PAYLOAD_MAX];
        const size_t payload_bytes = tracker_records_payload(unconfirmed, records, payload, sizeof(payload));
        uint16_t counter;
        if (payload_bytes == 0 || !port_next_counter(NULL, &counter)) {
            break;
        }
        const size_t length =
            tracker_lorawan_uplink(&keys, counter, TRACKER_PORT_FLASH_LOG, payload, payload_bytes, frames[slots]);
        if (length == 0) {
            break;
        }
        lengths[slots] = (uint8_t)length;
        s_window_records[slots] = (uint8_t)records;
        slots++;
    }
    return slots;
}

/* A message is marked in flash as confirmed only when the station has confirmed the frame that carried it. */
static void port_settled(void *context, uint8_t slots, uint8_t saved)
{
    for (uint8_t slot = 0; slot < slots; slot++) {
        if ((saved & (1u << slot)) == 0) {
            continue;
        }
        for (size_t i = 0; i < s_window_records[slot]; i++) {
            /* A flag that the flash did not keep leaves the message unconfirmed: it is offloaded again. */
            if (tlog_confirm(&s_log, s_window_ids[slot][i]) == 0) {
                s_messages_confirmed++;
            } else {
                ESP_LOGE(TAG, "message %lu could not be marked as confirmed", (unsigned long)s_window_ids[slot][i]);
            }
        }
    }
    ESP_LOGI(TAG, "a window of %u frames is settled, saved %02x; %lu messages wait", slots, saved,
             (unsigned long)s_log.unconfirmed);
}

static const lp0_tracker_port_t PORT = {
    .listen = port_listen,
    .transmit = port_transmit,
    .random = port_random,
    .next_counter = port_next_counter,
    .window = port_window,
    .settled = port_settled,
};

/* ---- settings ---- */

static bool has_keys(void)
{
    return s_settings.has_address && s_settings.has_network_key && s_settings.has_application_key;
}

esp_err_t lp0_tracker_init(uint16_t (*battery_mv)(void))
{
    s_battery_mv = battery_mv;
    s_lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_lock != NULL, ESP_ERR_NO_MEM, TAG, "lock");
    ESP_RETURN_ON_ERROR(nvs_open_from_partition(CONFIG_PARTITION, NVS_NAMESPACE, NVS_READWRITE, &s_nvs), TAG, "settings");

    /* By default the tracker's EUI is the station EUI of this M5, from its sixteen hex digits. */
    const char *eui = capture_station_eui();
    for (int i = 0; i < 8; i++) {
        uint8_t byte = 0;
        for (int j = 0; j < 2; j++) {
            const char c = eui[2 * i + j];
            byte = (uint8_t)(byte << 4 | (c <= '9' ? c - '0' : c - 'A' + 10));
        }
        s_settings.eui[i] = byte;
    }
    lp0_tracker_settings_t stored;
    size_t length = sizeof(stored);
    esp_err_t err = nvs_get_blob(s_nvs, NVS_SETTINGS, &stored, &length);
    ESP_RETURN_ON_FALSE(err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND, err, TAG, "tracker settings");
    if (err == ESP_OK && length == sizeof(stored)) {
        s_settings = stored;
    }
    uint8_t on = 0;
    err = nvs_get_u8(s_nvs, NVS_ON, &on);
    ESP_RETURN_ON_FALSE(err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND, err, TAG, "tracker mode");
    s_wanted = on != 0;
    /* After a restart the counter goes on at the end of the block that was reserved. */
    err = nvs_get_u16(s_nvs, NVS_TX_END, &s_counter_end);
    ESP_RETURN_ON_FALSE(err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND, err, TAG, "transmit counter");
    s_counter = s_counter_end;

    /* A device comes with an address and session keys of its own: random, made once and kept.
       Only the cluster key is the user's to give. What the user sets later replaces them. */
    if (!has_keys()) {
        uint8_t random[4];
        if (!s_settings.has_address) {
            port_random(NULL, random, sizeof(random));
            tracker_random_address(random, s_settings.address);
            s_settings.has_address = true;
        }
        if (!s_settings.has_network_key) {
            port_random(NULL, s_settings.network_key, sizeof(s_settings.network_key));
            s_settings.has_network_key = true;
        }
        if (!s_settings.has_application_key) {
            port_random(NULL, s_settings.application_key, sizeof(s_settings.application_key));
            s_settings.has_application_key = true;
        }
        ESP_RETURN_ON_ERROR(nvs_set_blob(s_nvs, NVS_SETTINGS, &s_settings, sizeof(s_settings)), TAG, "tracker settings");
        ESP_RETURN_ON_ERROR(nvs_commit(s_nvs), TAG, "tracker settings");
        ESP_LOGI(TAG, "this device made itself a device address and session keys");
    }

    /* The log in flash. Without it there is no tracker mode: lp0_tracker_begin() says why. */
    flog_flash_t flash;
    s_has_log = frame_log_tracker_flash(&flash);
    if (s_has_log) {
        ESP_RETURN_ON_FALSE(tlog_open(&s_log, &flash) == 0, ESP_FAIL, TAG, "the tracker's log");
        ESP_LOGI(TAG, "the log holds %lu messages, %lu of them wait for a station", (unsigned long)s_log.records,
                 (unsigned long)s_log.unconfirmed);
    }

    /* The chip's own temperature, for the status message. The tracker works without it. */
    const temperature_sensor_config_t sensor = TEMPERATURE_SENSOR_CONFIG_DEFAULT(-10, 80);
    if (temperature_sensor_install(&sensor, &s_temperature) != ESP_OK || temperature_sensor_enable(s_temperature) != ESP_OK) {
        ESP_LOGW(TAG, "no temperature sensor; status messages say 0 degrees");
        s_temperature = NULL;
    }
    ESP_LOGI(TAG, "tracker: address and keys %s, status every %lu s, position every %lu s, a visit every %lu s",
             has_keys() ? "set" : "NOT set", (unsigned long)s_settings.status_seconds,
             (unsigned long)s_settings.position_seconds, (unsigned long)s_settings.visit_seconds);
    return ESP_OK;
}

bool lp0_tracker_provisioned(void)
{
    lp0_station_settings_t cluster;
    lp0_station_get_settings(&cluster);
    return has_keys() && cluster.has_key && cluster.count > 0 && s_has_log;
}

bool lp0_tracker_wanted(void)
{
    return s_wanted;
}

void lp0_tracker_get_settings(lp0_tracker_settings_t *settings)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *settings = s_settings;
    xSemaphoreGive(s_lock);
}

esp_err_t lp0_tracker_set_settings(const lp0_tracker_settings_t *settings)
{
    static const uint8_t NO_EUI[8];
    ESP_RETURN_ON_FALSE(settings->visit_seconds >= VISIT_SECONDS_MIN && memcmp(settings->eui, NO_EUI, sizeof(NO_EUI)) != 0,
                        ESP_ERR_INVALID_ARG, TAG, "a visit interval of at least 30 s and an EUI that is not zero");
    ESP_RETURN_ON_ERROR(nvs_set_blob(s_nvs, NVS_SETTINGS, settings, sizeof(*settings)), TAG, "tracker settings");
    ESP_RETURN_ON_ERROR(nvs_commit(s_nvs), TAG, "tracker settings");
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_settings = *settings;
    const bool restart = s_active;
    xSemaphoreGive(s_lock);
    /* A tracker that is running goes on with the new settings at once. */
    return restart ? lp0_tracker_begin() : ESP_OK;
}

/* Remember across a restart whether the tracker mode is on. */
static void keep_wanted(bool wanted)
{
    if (s_wanted == wanted) {
        return;
    }
    s_wanted = wanted;
    if (nvs_set_u8(s_nvs, NVS_ON, wanted ? 1 : 0) != ESP_OK || nvs_commit(s_nvs) != ESP_OK) {
        ESP_LOGE(TAG, "the tracker mode could not be kept for the next start");
    }
}

/* ---- running ---- */

esp_err_t lp0_tracker_begin(void)
{
    ESP_RETURN_ON_FALSE(s_has_log, ESP_ERR_INVALID_STATE, TAG,
                        "stored frames lie where the tracker's log goes: take them off, clear them and restart");
    ESP_RETURN_ON_FALSE(lp0_tracker_provisioned(), ESP_ERR_INVALID_STATE, TAG,
                        "set the cluster key first");
    lp0_station_end();
    lp0_station_settings_t cluster;
    lp0_station_get_settings(&cluster);
    const uint8_t bandwidth = cluster.radio.bandwidth_khz == 125   ? LR11XX_RADIO_LORA_BW_125
                              : cluster.radio.bandwidth_khz == 250 ? LR11XX_RADIO_LORA_BW_250
                                                                   : LR11XX_RADIO_LORA_BW_500;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    struct lp0_settings_snapshot settings = {
        .node = {ROLE_TRACKER, 0, cluster.count, cluster.radio.region_bounds ? 1 : 0, 0},
        .radio = {cluster.radio.spreading_factor, bandwidth, cluster.radio.coding_rate, 0},
        .lr_region = cluster.radio.region,
        /* A tracker sends where the stations listen, and hears them where they answer. */
        .tx_hz = cluster.radio.listen_hz,
        .rx_hz = cluster.radio.answer_hz,
    };
    memcpy(settings.link.key, cluster.key, sizeof(cluster.key));
    memcpy(settings.link.address, s_settings.address, sizeof(s_settings.address));
    memcpy(settings.eui, s_settings.eui, sizeof(s_settings.eui));
    const int err = lp0_tracker_start(&s_tracker, &settings, &PORT, now_ms());
    s_active = err == 0;
    if (s_active) {
        /* A status message soon, as a collar sends one when it starts, and then a first visit.
           Not at once: a device that starts as a tracker has not read its clock and its battery yet. */
        const int64_t now = now_ms();
        s_next_status_ms = now + FIRST_STATUS_MS;
        s_first_status_due = true;
        s_next_position_ms = now;
        s_fix_asked_ms = 0;
        s_visit_after_fix = false;
        s_next_visit_ms = now + FIRST_STATUS_MS + 2000;
    }
    xSemaphoreGive(s_lock);
    ESP_RETURN_ON_FALSE(err == 0, ESP_FAIL, TAG, "the tracker settings are refused (%d)", err);
    keep_wanted(true);
    ESP_LOGW(TAG, "tracker mode: this device sends a DISCOVER on %lu Hz at %d dBm every %lu s while it has messages",
             (unsigned long)cluster.radio.listen_hz, (int)cluster.radio.power_dbm, (unsigned long)s_settings.visit_seconds);
    return ESP_OK;
}

void lp0_tracker_end(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_active = false;
    xSemaphoreGive(s_lock);
    keep_wanted(false);
}

bool lp0_tracker_active(void)
{
    return s_active;
}

const char *lp0_tracker_state(void)
{
    if (!s_active) {
        return "off";
    }
    switch (s_tracker.phase) {
    case LP0_TRACKER_IDLE:
        return "waiting";
    case LP0_TRACKER_DISCOVER_TX:
    case LP0_TRACKER_OFFER_RX:
    case LP0_TRACKER_SELECT_TX:
    case LP0_TRACKER_ACCEPT_RX:
        return "discovering";
    case LP0_TRACKER_SWITCH_WAIT:
    case LP0_TRACKER_PROBE_WAIT:
    case LP0_TRACKER_PROBE_TX:
    case LP0_TRACKER_READY_RX:
        return "linking";
    case LP0_TRACKER_DATA_WAIT:
    case LP0_TRACKER_DATA_TX:
    case LP0_TRACKER_RECEIPT_RX:
    case LP0_TRACKER_REQUEST_TX:
        return "sending";
    default:
        return "finishing";
    }
}

void lp0_tracker_get_counts(lp0_tracker_counts_t *counts)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *counts = (lp0_tracker_counts_t){
        .queued = s_log.unconfirmed,
        .stored = s_log.records,
        .positions = s_log.positions,
        .queued_positions = s_log.unconfirmed_positions,
        .newest_seconds = s_log.newest_seconds,
        .capacity = s_has_log ? tlog_capacity(&s_log) : 0,
        .overwritten = s_log.overwritten,
        .discovers = s_tracker.counters.discovers,
        .unanswered = s_tracker.counters.unanswered,
        .visits_complete = s_tracker.counters.visits_complete,
        .visits_partial = s_tracker.counters.visits_partial,
        .visits_lost = s_tracker.counters.visits_lost,
        .frames_confirmed = s_tracker.counters.frames_confirmed,
        .messages_confirmed = s_messages_confirmed,
        .last_visit = s_last_visit,
        .last_visit_age_seconds = (now_ms() - s_last_visit_ms) / 1000,
    };
    const int64_t wait_ms = s_next_visit_ms - now_ms();
    if (s_active && s_tracker.phase == LP0_TRACKER_IDLE && s_log.unconfirmed > 0 && wait_ms > 0) {
        counts->next_visit_seconds = (uint32_t)((wait_ms + 999) / 1000);
    }
    xSemaphoreGive(s_lock);
}

size_t lp0_tracker_reports(lp0_tracker_report_t *reports, size_t capacity)
{
    static tlog_entry_t entries[LP0_TRACKER_LOG];
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const size_t count = s_has_log ? tlog_newest(&s_log, entries, MIN(capacity, (size_t)LP0_TRACKER_LOG)) : 0;
    for (size_t i = 0; i < count; i++) {
        reports[i] = (lp0_tracker_report_t){
            .id = entries[i].id,
            .port = entries[i].record.port,
            .unix_seconds = entries[i].record.unix_seconds,
            .confirmed = entries[i].confirmed,
        };
        memcpy(reports[i].message, entries[i].record.message, TRACKER_MESSAGE_BYTES);
    }
    xSemaphoreGive(s_lock);
    return count;
}

esp_err_t lp0_tracker_clear(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    /* In a visit the frames on their way are made of these messages. */
    const bool busy = s_active && s_tracker.phase != LP0_TRACKER_IDLE;
    esp_err_t err = busy ? ESP_ERR_INVALID_STATE : ESP_OK;
    if (!busy && s_has_log && tlog_clear(&s_log) != 0) {
        ESP_LOGE(TAG, "the log could not be erased");
        err = ESP_FAIL;
    }
    xSemaphoreGive(s_lock);
    return err;
}

esp_err_t lp0_tracker_send_now(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const bool active = s_active;
    if (active) {
        /* The status goes at once. The position follows with a new fix, and with it another visit. */
        const int64_t now = now_ms();
        s_next_status_ms = now;
        s_first_status_due = true;
        s_visit_after_fix = true;
        ask_for_fix(now);
        s_next_visit_ms = now;
    }
    xSemaphoreGive(s_lock);
    return active ? ESP_OK : ESP_ERR_INVALID_STATE;
}

/* Say in the log how a visit ended, when one did, and keep it for the offload screen. */
static void note_changes(lp0_tracker_phase_t before, const lp0_tracker_counters_t *counters)
{
    if (s_tracker.phase != before) {
        ESP_LOGI(TAG, "phase %d -> %d", (int)before, (int)s_tracker.phase);
    }
    const lp0_tracker_counters_t *now = &s_tracker.counters;
    if (now->unanswered != counters->unanswered) {
        ESP_LOGI(TAG, "no station answered");
    }
    if (now->visits_complete != counters->visits_complete || now->visits_partial != counters->visits_partial) {
        ESP_LOGI(TAG, "a visit ended %s: %lu frames confirmed so far, %lu messages wait",
                 now->visits_complete != counters->visits_complete ? "complete" : "partial",
                 (unsigned long)now->frames_confirmed, (unsigned long)s_log.unconfirmed);
        s_last_visit = now->visits_complete != counters->visits_complete ? "complete" : "partial";
        s_last_visit_ms = now_ms();
    }
    if (now->visits_lost != counters->visits_lost) {
        s_last_visit = "lost";
        s_last_visit_ms = now_ms();
        ESP_LOGW(TAG, "a visit was lost; %lu messages wait", (unsigned long)s_log.unconfirmed);
    }
}

void lp0_tracker_handle(const radio_frame_t *event)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_active) {
        const lp0_tracker_phase_t before = s_tracker.phase;
        const lp0_tracker_counters_t counters = s_tracker.counters;
        switch (event->event) {
        case RADIO_EVENT_FRAME:
            lp0_tracker_on_frame(&s_tracker, event->data, event->size, event->uptime_us / 1000, event->rssi_dbm);
            break;
        case RADIO_EVENT_TX_DONE:
            lp0_tracker_on_tx_done(&s_tracker, event->uptime_us / 1000);
            break;
        case RADIO_EVENT_TX_FAILED:
            ESP_LOGW(TAG, "a frame of the tracker was not sent");
            lp0_tracker_on_tx_failed(&s_tracker);
            break;
        }
        note_changes(before, &counters);
    }
    xSemaphoreGive(s_lock);
}

void lp0_tracker_tick(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_active) {
        const int64_t now = now_ms();
        /* A message is written to flash between visits only: a write, and now and then the
           erasing of a sector, must not hold up the turns of a visit. One that is due waits. */
        const bool idle = s_tracker.phase == LP0_TRACKER_IDLE;
        /* The one at the start is made whatever the interval, also when that is "never". A device
           that does not know the time makes none: the one that is due is made when it does. */
        if (tracker_status_due(idle, has_time(), s_first_status_due, s_settings.status_seconds, now, s_next_status_ms)) {
            s_first_status_due = false;
            s_next_status_ms = now + (int64_t)s_settings.status_seconds * 1000;
            queue_status();
        }
        if (s_settings.position_seconds != 0 && now >= s_next_position_ms) {
            s_next_position_ms = now + (int64_t)s_settings.position_seconds * 1000;
            ask_for_fix(now);
        }
        if (idle) {
            follow_fix(now);
        }
        const lp0_tracker_phase_t before = s_tracker.phase;
        const lp0_tracker_counters_t counters = s_tracker.counters;
        if (s_tracker.phase == LP0_TRACKER_IDLE && s_log.unconfirmed > 0 && now >= s_next_visit_ms) {
            s_next_visit_ms = now + (int64_t)s_settings.visit_seconds * 1000;
            if (!lp0_tracker_visit(&s_tracker, now)) {
                ESP_LOGE(TAG, "a DISCOVER could not be made");
            }
        }
        lp0_tracker_on_tick(&s_tracker, now);
        note_changes(before, &counters);
    }
    xSemaphoreGive(s_lock);
}
