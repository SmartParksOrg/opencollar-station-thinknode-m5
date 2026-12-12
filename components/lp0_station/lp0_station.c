/*
 * The LP0 station on the device, see lp0_station.h. Runs on unit B (docs/hardware/thinknode-m5.md).
 */

#include "lp0_station.h"

#include <string.h>

#include "bootloader_random.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"

#include "capture.h"
#include "frame_log.h"
#include "heard.h"
#include "lp0_station_core.h"
#include "stored_summary.h"
#include "timekeeping.h"

static const char *TAG = "lp0";

/* The settings live in the `cfg` partition, which frame_log_init() has opened. */
#define CONFIG_PARTITION   "cfg"
#define NVS_NAMESPACE      "lp0"
#define NVS_KEY            "key"
#define NVS_ID             "id"
#define NVS_COUNT          "count"
#define NVS_TX_END         "tx_end"

#define NVS_RADIO          "radio"
#define ROLE_STATION       2
/* Transmit counters are reserved in flash this many at a time, so a restart never reuses one. */
#define COUNTER_BLOCK      64u

static nvs_handle_t s_nvs;
static SemaphoreHandle_t s_lock;
static lp0_station_stored_t s_on_stored;
static lp0_station_t s_station;
static bool s_active;
static bool s_has_key;
static uint8_t s_key[16];
/* The collar firmware's defaults (lp0_node_params): slot 0 of 10 response slots. */
static uint8_t s_id = 0;
static uint8_t s_count = 10;
/* The collar firmware's defaults: EU868, 869.15 MHz both ways, SF7 at 250 kHz, 4/5. */
static lp0_station_radio_t s_radio = {
    .region = SMTC_MODEM_REGION_EU_868,
    .region_bounds = true,
    .listen_hz = 869150000,
    .answer_hz = 869150000,
    .spreading_factor = 7,
    .bandwidth_khz = 250,
    .coding_rate = 1,
    .power_dbm = CONFIG_STATION_LP0_TX_POWER_DBM,
};
static uint16_t s_counter;
static uint16_t s_counter_end;
/* The last visit that stored a frame, for the offload screen. Written by the task that reads the radio. */
static portMUX_TYPE s_last_lock = portMUX_INITIALIZER_UNLOCKED;
/* What the stored frames are, for the log screen. */
static stored_summary_t s_summary;
static SemaphoreHandle_t s_summary_lock;
static struct {
    bool seen;
    uint32_t session_id;
    uint32_t frames;
    uint32_t address;
    int64_t stored_ms;
    uint32_t finished_before; /* the station's counters when the visit stored its first frame */
    uint32_t lost_before;
} s_last;

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

/* ---- what the protocol logic needs from the device ---- */

static radio_profile_t radio_setting(const lp0_station_phy_t *phy)
{
    return (radio_profile_t){
        .name = "lp0_station",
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
#if CONFIG_STATION_LP0_CYCLED_LISTEN
    /* While it waits for a tracker the radio may sleep between listens: a DISCOVER comes
       with a preamble longer than one cycle. In a visit it listens without end. */
    uint16_t listen_ms, sleep_ms;
    if (s_station.phase == LP0_STATION_LISTENING && lp0_station_listen_cycle(&s_station, &listen_ms, &sleep_ms)) {
        ESP_ERROR_CHECK(radio_listen_cycled(&setting, listen_ms, sleep_ms));
        return;
    }
#endif
    ESP_ERROR_CHECK(radio_listen(&setting));
}

static void port_transmit(void *context, const lp0_station_phy_t *phy, const uint8_t *frame, size_t length, int64_t at_ms)
{
    const radio_profile_t setting = radio_setting(phy);
    ESP_ERROR_CHECK(radio_transmit(&setting, frame, length, at_ms * 1000));
}

static bool port_storage_ready(void *context)
{
    frame_log_info_t info;
    frame_log_info(&info);
    return info.free_bytes >= STATION_LINE_MAX_CHARS;
}

/* The frame as one station line, into the frame log. True only when the log has it. */
static bool port_store(void *context, const lp0_station_frame_t *frame)
{
    static char line[STATION_LINE_MAX_CHARS];
    char source[STATION_EUI_CHARS + 1];
    for (int i = 0; i < 8; i++) {
        static const char HEX[] = "0123456789ABCDEF";
        source[2 * i] = HEX[frame->source_eui[i] >> 4];
        source[2 * i + 1] = HEX[frame->source_eui[i] & 0x0F];
    }
    source[STATION_EUI_CHARS] = '\0';
    timekeeping_source_t time_source;
    const int64_t unix_seconds = timekeeping_unix_at(frame->received_ms * 1000, &time_source);
    /* Where the station is, when a fix is not older than an hour. */
    int32_t latitude = 0, longitude = 0;
    int64_t fix_age = 0;
    const bool has_position = timekeeping_position(&latitude, &longitude, &fix_age) && fix_age <= 3600;
    const station_line_t fields = {
        .station_eui = capture_station_eui(),
        /* Without a clock the time counts from start, and the line says so. */
        .unix_seconds = unix_seconds,
        .time_source = timekeeping_source_name(time_source),
        .mode = "lp0",
        .sequence = frame_log_next_sequence(),
        .frequency_hz = frame->phy.frequency_hz,
        .spreading_factor = frame->phy.spreading_factor,
        .bandwidth_khz = frame->phy.bandwidth_khz,
        .rssi_dbm = frame->rssi_dbm,
        .snr_db = frame->snr_db,
        .data = frame->inner,
        .size = frame->length,
        .lp0_version = LP0_CODEC_VERSION,
        .lp0_source_eui = source,
        .lp0_session = frame->session_id,
        .lp0_window = frame->window,
        .lp0_slot = frame->slot,
        .has_position = has_position,
        .latitude_e7 = latitude,
        .longitude_e7 = longitude,
    };
    const int length = station_line_format(&fields, line, sizeof(line));
    frame_log_info_t before;
    frame_log_info(&before);
    if (length <= 0 || frame_log_store(line, (size_t)length) != ESP_OK) {
        return false;
    }
    xSemaphoreTake(s_summary_lock, portMAX_DELAY);
    if (before.records == 0) {
        stored_summary_reset(&s_summary); /* the log was cleared since the last frame */
    }
    stored_summary_add(&s_summary, line);
    xSemaphoreGive(s_summary_lock);
    /* A STATUS frame has no session: it is another station's own report. */
    heard_note(frame->session_id == 0 ? HEARD_LP0_STATION : HEARD_LP0_TRACKER, frame->source_eui,
               sizeof(frame->source_eui), frame->rssi_dbm, frame->snr_db);
    if (frame->session_id != 0) {
        /* A LoRaWAN uplink carries its DevAddr after its first byte, low byte first. */
        const uint32_t address = frame->length < 5 ? 0
                                                   : (uint32_t)frame->inner[1] | (uint32_t)frame->inner[2] << 8 |
                                                         (uint32_t)frame->inner[3] << 16 | (uint32_t)frame->inner[4] << 24;
        portENTER_CRITICAL(&s_last_lock);
        if (!s_last.seen || s_last.session_id != frame->session_id) {
            s_last.seen = true;
            s_last.session_id = frame->session_id;
            s_last.frames = 0;
            s_last.finished_before = s_station.counters.visits_finished;
            s_last.lost_before = s_station.counters.visits_lost;
        }
        s_last.frames++;
        s_last.address = address;
        s_last.stored_ms = now_ms();
        portEXIT_CRITICAL(&s_last_lock);
    }
    if (s_on_stored != NULL) {
        s_on_stored(line);
    }
    return true;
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

static const lp0_station_port_t PORT = {
    .listen = port_listen,
    .transmit = port_transmit,
    .store = port_store,
    .storage_ready = port_storage_ready,
    .random = port_random,
    .next_counter = port_next_counter,
};

/* ---- settings ---- */

static void fill_settings(struct lp0_settings_snapshot *settings, const lp0_station_radio_t *radio)
{
    const uint8_t bandwidth = radio->bandwidth_khz == 125   ? LR11XX_RADIO_LORA_BW_125
                              : radio->bandwidth_khz == 250 ? LR11XX_RADIO_LORA_BW_250
                              : radio->bandwidth_khz == 500 ? LR11XX_RADIO_LORA_BW_500
                                                            : 0;
    *settings = (struct lp0_settings_snapshot){
        .node = {ROLE_STATION, s_id, s_count, radio->region_bounds ? 1 : 0, 0},
        .radio = {radio->spreading_factor, bandwidth, radio->coding_rate, 0},
        .lr_region = radio->region,
        /* In the LP0 core a station hears on rx_hz and answers on tx_hz. */
        .tx_hz = radio->answer_hz,
        .rx_hz = radio->listen_hz,
    };
    memcpy(settings->link.key, s_key, sizeof(s_key));
    /* The station EUI, from its sixteen hex digits. */
    const char *eui = capture_station_eui();
    for (int i = 0; i < 8; i++) {
        uint8_t byte = 0;
        for (int j = 0; j < 2; j++) {
            const char c = eui[2 * i + j];
            byte = (uint8_t)(byte << 4 | (c <= '9' ? c - '0' : c - 'A' + 10));
        }
        settings->eui[i] = byte;
    }
}

static bool summarise(const char *record, size_t length, uint32_t sequence, void *arg)
{
    stored_summary_add(&s_summary, record);
    return true;
}

esp_err_t lp0_station_init(lp0_station_stored_t on_stored)
{
    s_on_stored = on_stored;
    s_lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_lock != NULL, ESP_ERR_NO_MEM, TAG, "lock");
    ESP_RETURN_ON_ERROR(nvs_open_from_partition(CONFIG_PARTITION, NVS_NAMESPACE, NVS_READWRITE, &s_nvs), TAG, "settings");

    size_t length = sizeof(s_key);
    esp_err_t err = nvs_get_blob(s_nvs, NVS_KEY, s_key, &length);
    ESP_RETURN_ON_FALSE(err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND, err, TAG, "cluster key");
    s_has_key = err == ESP_OK && length == sizeof(s_key);
    err = nvs_get_u8(s_nvs, NVS_ID, &s_id);
    ESP_RETURN_ON_FALSE(err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND, err, TAG, "station id");
    err = nvs_get_u8(s_nvs, NVS_COUNT, &s_count);
    ESP_RETURN_ON_FALSE(err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND, err, TAG, "station count");
    /* After a restart the counter goes on at the end of the block that was reserved. */
    err = nvs_get_u16(s_nvs, NVS_TX_END, &s_counter_end);
    ESP_RETURN_ON_FALSE(err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND, err, TAG, "transmit counter");
    s_counter = s_counter_end;

    lp0_station_radio_t stored;
    length = sizeof(stored);
    err = nvs_get_blob(s_nvs, NVS_RADIO, &stored, &length);
    ESP_RETURN_ON_FALSE(err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND, err, TAG, "radio settings");
    if (err == ESP_OK && length == sizeof(stored)) {
        s_radio = stored;
    }
    ESP_ERROR_CHECK(radio_set_tx_power(s_radio.power_dbm));

    /* What is in the frame log already, for the log screen. */
    s_summary_lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_summary_lock != NULL, ESP_ERR_NO_MEM, TAG, "lock");
    ESP_RETURN_ON_ERROR(frame_log_read_all(summarise, NULL), TAG, "the stored frames");

    ESP_LOGI(TAG, "station %u of %u, cluster key %s, %lu Hz, SF%u, %u kHz", s_id, s_count, s_has_key ? "set" : "NOT set",
             (unsigned long)s_radio.listen_hz, s_radio.spreading_factor, s_radio.bandwidth_khz);
    return ESP_OK;
}

bool lp0_station_provisioned(void)
{
    return s_has_key && s_count > 0 && s_id < s_count;
}

esp_err_t lp0_station_set_key(const uint8_t key[16])
{
    ESP_RETURN_ON_ERROR(nvs_set_blob(s_nvs, NVS_KEY, key, sizeof(s_key)), TAG, "cluster key");
    ESP_RETURN_ON_ERROR(nvs_commit(s_nvs), TAG, "cluster key");
    xSemaphoreTake(s_lock, portMAX_DELAY);
    memcpy(s_key, key, sizeof(s_key));
    s_has_key = true;
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

esp_err_t lp0_station_set_place(uint8_t id, uint8_t count)
{
    ESP_RETURN_ON_FALSE(count > 0 && id < count, ESP_ERR_INVALID_ARG, TAG, "the id must be below the count");
    ESP_RETURN_ON_ERROR(nvs_set_u8(s_nvs, NVS_ID, id), TAG, "station id");
    ESP_RETURN_ON_ERROR(nvs_set_u8(s_nvs, NVS_COUNT, count), TAG, "station count");
    ESP_RETURN_ON_ERROR(nvs_commit(s_nvs), TAG, "station place");
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_id = id;
    s_count = count;
    xSemaphoreGive(s_lock);
    return ESP_OK;
}

void lp0_station_get_settings(lp0_station_settings_t *settings)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *settings = (lp0_station_settings_t){
        .has_key = s_has_key,
        .id = s_id,
        .count = s_count,
        .radio = s_radio,
#if CONFIG_STATION_LP0_CYCLED_LISTEN
        .cycled_listen = true,
#endif
    };
    memcpy(settings->key, s_key, sizeof(s_key));
    xSemaphoreGive(s_lock);
}

esp_err_t lp0_station_set_radio(const lp0_station_radio_t *radio)
{
    /* Checked as the station itself would check them at its start, on a station of its own. */
    struct lp0_settings_snapshot settings;
    static const uint8_t ANY_KEY[16];
    ESP_RETURN_ON_FALSE(radio->power_dbm >= -9 && radio->power_dbm <= 22, ESP_ERR_INVALID_ARG, TAG, "power");
    xSemaphoreTake(s_lock, portMAX_DELAY);
    fill_settings(&settings, radio);
    memcpy(settings.link.key, ANY_KEY, sizeof(ANY_KEY));
    xSemaphoreGive(s_lock);
    struct lp0_handover_policy policy;
    ESP_RETURN_ON_FALSE(settings.radio[1] != 0 && lp0_handover_prepare(&settings, &policy) == 0, ESP_ERR_INVALID_ARG, TAG,
                        "the LP0 protocol cannot use these radio settings");

    ESP_RETURN_ON_ERROR(nvs_set_blob(s_nvs, NVS_RADIO, radio, sizeof(*radio)), TAG, "radio settings");
    ESP_RETURN_ON_ERROR(nvs_commit(s_nvs), TAG, "radio settings");
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_radio = *radio;
    const bool restart = s_active;
    xSemaphoreGive(s_lock);
    ESP_RETURN_ON_ERROR(radio_set_tx_power(radio->power_dbm), TAG, "power");
    /* A station that is answering trackers goes on with the new settings at once. */
    return restart ? lp0_station_begin() : ESP_OK;
}

/* ---- running ---- */

esp_err_t lp0_station_begin(void)
{
    ESP_RETURN_ON_FALSE(lp0_station_provisioned(), ESP_ERR_INVALID_STATE, TAG,
                        "set the cluster key and the station's place first");
    xSemaphoreTake(s_lock, portMAX_DELAY);
    struct lp0_settings_snapshot settings;
    fill_settings(&settings, &s_radio);
    const int err = lp0_station_start(&s_station, &settings, &PORT, now_ms());
    s_active = err == 0;
    /* A station that starts anew counts its visits anew. */
    portENTER_CRITICAL(&s_last_lock);
    s_last.seen = false;
    portEXIT_CRITICAL(&s_last_lock);
    xSemaphoreGive(s_lock);
    ESP_RETURN_ON_FALSE(err == 0, ESP_FAIL, TAG, "the station settings are refused (%d)", err);
    ESP_LOGI(TAG, "station mode: hearing trackers on %lu Hz, answering on %lu Hz at %d dBm",
             (unsigned long)s_radio.listen_hz, (unsigned long)s_radio.answer_hz, (int)s_radio.power_dbm);
    return ESP_OK;
}

void lp0_station_end(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_active = false;
    xSemaphoreGive(s_lock);
}

bool lp0_station_active(void)
{
    return s_active;
}

void lp0_station_get_log(lp0_station_log_t *log)
{
    frame_log_info_t stored;
    frame_log_info(&stored);
    xSemaphoreTake(s_summary_lock, portMAX_DELAY);
    /* An empty log has no trackers, whatever was counted before it was cleared. */
    *log = stored.records == 0 ? (lp0_station_log_t){0}
                               : (lp0_station_log_t){
                                     .trackers = s_summary.tracker_count,
                                     .more_trackers = s_summary.more_trackers,
                                     .has_newest = s_summary.has_newest,
                                     .newest_seconds = s_summary.newest_seconds,
                                 };
    xSemaphoreGive(s_summary_lock);
}

void lp0_station_get_offload(lp0_station_offload_t *offload)
{
    portENTER_CRITICAL(&s_last_lock);
    *offload = (lp0_station_offload_t){
        .visits = s_station.counters.visits_opened,
        .has_last = s_last.seen,
        .last_frames = s_last.frames,
        .last_address = s_last.address,
        .last_age_seconds = (now_ms() - s_last.stored_ms) / 1000,
        .last_end = s_station.counters.visits_finished != s_last.finished_before ? "complete"
                    : s_station.counters.visits_lost != s_last.lost_before       ? "lost"
                                                                                 : "running",
    };
    portEXIT_CRITICAL(&s_last_lock);
}

const char *lp0_station_state(void)
{
    if (!s_active) {
        return "off";
    }
    switch (s_station.phase) {
    case LP0_STATION_LISTENING:
        return "listening";
    case LP0_STATION_OFFER_TX:
    case LP0_STATION_PENDING:
    case LP0_STATION_ACCEPT_TX:
        return "discovered";
    case LP0_STATION_SWITCH_WAIT:
    case LP0_STATION_LINK:
    case LP0_STATION_READY_TX:
        return "linking";
    case LP0_STATION_RECEIVING:
    case LP0_STATION_RECEIPT_TX:
        return "receiving";
    default:
        return "finishing";
    }
}

void lp0_station_handle(const radio_frame_t *event)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_active) {
        const lp0_station_phase_t before = s_station.phase;
        switch (event->event) {
        case RADIO_EVENT_FRAME:
            lp0_station_on_frame(&s_station, event->data, event->size, event->uptime_us / 1000, event->rssi_dbm,
                                 event->snr_db);
            break;
        case RADIO_EVENT_TX_DONE:
            lp0_station_on_tx_done(&s_station, event->uptime_us / 1000);
            break;
        case RADIO_EVENT_TX_FAILED:
            /* Nothing went out. The station's own watchdog ends the visit. */
            ESP_LOGW(TAG, "a frame of the station was not sent");
            break;
        }
        if (s_station.phase != before) {
            ESP_LOGI(TAG, "phase %d -> %d", (int)before, (int)s_station.phase);
        }
    }
    xSemaphoreGive(s_lock);
}

void lp0_station_tick(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_active) {
        const lp0_station_phase_t before = s_station.phase;
        lp0_station_on_tick(&s_station, now_ms());
        if (s_station.phase != before) {
            ESP_LOGI(TAG, "phase %d -> %d", (int)before, (int)s_station.phase);
        }
    }
    xSemaphoreGive(s_lock);
}
