/*
 * Capture: turns a received frame and its metadata into one station line. The line
 * itself is written by station_line.c, which the host tests build too.
 */

#include "capture.h"

#include <stdatomic.h>

#include "esp_check.h"
#include "esp_log.h"
#include "esp_mac.h"

#include "timekeeping.h"

static const char *TAG = "capture";

static char s_station_eui[STATION_EUI_CHARS + 1];
static atomic_uint s_sequence;

esp_err_t capture_init(void)
{
    uint8_t mac[6];
    ESP_RETURN_ON_ERROR(esp_base_mac_addr_get(mac), TAG, "base MAC");
    station_eui_from_mac(mac, s_station_eui);
    ESP_LOGI(TAG, "station EUI %s", s_station_eui);
    return ESP_OK;
}

const char *capture_station_eui(void)
{
    return s_station_eui;
}

esp_err_t capture_line(const radio_frame_t *frame, char *out, size_t out_size)
{
    ESP_RETURN_ON_FALSE(s_station_eui[0] != '\0', ESP_ERR_INVALID_STATE, TAG, "capture_init() comes first");
    timekeeping_source_t source;
    const int64_t unix_seconds = timekeeping_unix_at(frame->uptime_us, &source);
    /* Where the station is, when a fix is not older than an hour. */
    int32_t latitude = 0, longitude = 0;
    int64_t fix_age = 0;
    const bool has_position = timekeeping_position(&latitude, &longitude, &fix_age) && fix_age <= 3600;
    const station_line_t line = {
        .station_eui = s_station_eui,
        /* Without a clock the time counts from start, and the line says so. */
        .unix_seconds = unix_seconds,
        .time_source = timekeeping_source_name(source),
        .mode = frame->profile.mode,
        .sequence = atomic_fetch_add(&s_sequence, 1),
        .frequency_hz = frame->profile.frequency_hz,
        .spreading_factor = frame->profile.spreading_factor,
        .bandwidth_khz = frame->profile.bandwidth_khz,
        .rssi_dbm = frame->rssi_dbm,
        .snr_db = frame->snr_db,
        .data = frame->data,
        .size = frame->size,
        .has_position = has_position,
        .latitude_e7 = latitude,
        .longitude_e7 = longitude,
    };
    ESP_RETURN_ON_FALSE(station_line_format(&line, out, out_size) > 0, ESP_ERR_INVALID_SIZE, TAG,
                        "a frame of %u bytes gives no line", (unsigned)frame->size);
    return ESP_OK;
}
