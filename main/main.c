/*
 * OpenCollar station for the Elecrow ThinkNode M5.
 *
 * The application entry: it starts the components in order and joins them. A frame goes
 * from the radio through capture to the serial port; main is the only place that knows
 * all three.
 *
 * The default firmware only receives. A firmware built with CONFIG_STATION_RADIO_TX_ENABLE
 * is also an LP0 station: it answers trackers and takes their offload.
 */

#include <stdio.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "board.h"
#include "capture.h"
#include "display.h"
#include "frame_log.h"
#include "lp0_station.h"
#include "radio.h"
#include "transfer_serial.h"

static const char *TAG = "main";

#define FRAME_TASK_STACK_BYTES 4096
#define COUNTERS_LOG_SECONDS   60

/*
 * The e-paper needs seconds for one refresh. It gets a task of its own at the lowest
 * priority, so the radio never waits for it. A station without a working display still
 * does its work: an error here is logged and nothing more.
 */
static void display_task(void *arg)
{
    esp_err_t err = display_init();
    if (err == ESP_OK) {
        err = display_show_logo();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "display: %s; the station continues without it", esp_err_to_name(err));
    }
    vTaskDelete(NULL);
}

/* Every frame the radio hands over becomes one line on the serial port. */
static void frame_task(void *arg)
{
    static radio_frame_t frame;
    static char line[STATION_LINE_MAX_CHARS];
    TickType_t last_log = xTaskGetTickCount();
    for (;;) {
        const bool received = radio_receive(&frame, pdMS_TO_TICKS(50)) == ESP_OK;
#if CONFIG_STATION_RADIO_TX_ENABLE
        if (lp0_station_active()) {
            /* The station takes every event; what it stores it also prints. */
            if (received) {
                lp0_station_handle(&frame);
            }
            lp0_station_tick();
        } else
#endif
        if (received && frame.event == RADIO_EVENT_FRAME) {
            ESP_ERROR_CHECK(capture_line(&frame, line, sizeof(line)));
            ESP_ERROR_CHECK(transfer_serial_write_line(line));
        }
        if (xTaskGetTickCount() - last_log >= pdMS_TO_TICKS(COUNTERS_LOG_SECONDS * 1000)) {
            last_log = xTaskGetTickCount();
            radio_counters_t counters;
            radio_counters(&counters);
            ESP_LOGI(TAG, "%s: %lu frames, %lu CRC errors, %lu header errors, %lu dropped", radio_profile()->name,
                     (unsigned long)counters.frames, (unsigned long)counters.crc_errors,
                     (unsigned long)counters.header_errors, (unsigned long)counters.dropped);
        }
    }
}

#if CONFIG_STATION_RADIO_TX_ENABLE
static void on_stored(const char *line)
{
    ESP_ERROR_CHECK(transfer_serial_write_line(line));
}

/* "lp0 key <32 hex digits>", "lp0 place <id> <count>", "lp0 start", "lp0 stop". */
static bool on_lp0_command(const char *arguments)
{
    unsigned id, count;
    if (strncmp(arguments, "key ", 4) == 0 && strlen(arguments + 4) == 32) {
        uint8_t key[16];
        for (int i = 0; i < 16; i++) {
            unsigned byte;
            if (sscanf(arguments + 4 + 2 * i, "%2x", &byte) != 1) {
                return false;
            }
            key[i] = (uint8_t)byte;
        }
        ESP_ERROR_CHECK(lp0_station_set_key(key));
        ESP_LOGI(TAG, "lp0: cluster key stored"); /* the key itself is never shown */
        return true;
    }
    if (sscanf(arguments, "place %u %u", &id, &count) == 2 && count > 0 && count <= 255 && id < count) {
        ESP_ERROR_CHECK(lp0_station_set_place((uint8_t)id, (uint8_t)count));
        ESP_LOGI(TAG, "lp0: station %u of %u", id, count);
        return true;
    }
    if (strcmp(arguments, "start") == 0) {
        if (lp0_station_begin() != ESP_OK) {
            ESP_LOGW(TAG, "lp0: not started");
        }
        return true;
    }
    if (strcmp(arguments, "stop") == 0) {
        lp0_station_end();
        ESP_ERROR_CHECK(radio_set_profile(RADIO_PROFILE_LP1_MONITOR));
        ESP_LOGI(TAG, "lp0: station mode off");
        return true;
    }
    return false;
}
#endif

static bool print_stored_line(const char *record, size_t length, uint32_t sequence, void *arg)
{
    ESP_ERROR_CHECK(transfer_serial_write_line(record));
    return true;
}

/* The text commands, see protocol/serial.md. */
static void on_command(const char *line)
{
    static const char PREFIX[] = "radio ";
    radio_profile_id_t profile;
    if (strcmp(line, "frames") == 0) {
        frame_log_info_t info;
        frame_log_info(&info);
        ESP_LOGI(TAG, "frames: %lu stored, next sequence %lu%s", (unsigned long)info.records,
                 (unsigned long)info.next_sequence, info.free_bytes == 0 ? ", log FULL" : "");
        ESP_ERROR_CHECK(frame_log_read_all(print_stored_line, NULL));
        ESP_LOGI(TAG, "frames: end");
        return;
    }
    if (strcmp(line, "frames clear") == 0) {
        ESP_ERROR_CHECK(frame_log_clear());
        ESP_LOGI(TAG, "frames: cleared");
        return;
    }
#if CONFIG_STATION_RADIO_TX_ENABLE
    if (strncmp(line, "lp0 ", 4) == 0 && on_lp0_command(line + 4)) {
        return;
    }
    if (strncmp(line, PREFIX, strlen(PREFIX)) == 0 && lp0_station_active()) {
        ESP_LOGW(TAG, "the station mode is on; \"lp0 stop\" first");
        return;
    }
#endif
    if (strncmp(line, PREFIX, strlen(PREFIX)) == 0 &&
        radio_profile_by_name(line + strlen(PREFIX), &profile) == ESP_OK) {
        ESP_ERROR_CHECK(radio_set_profile(profile));
        return;
    }
    ESP_LOGW(TAG, "unknown command \"%s\"; known: radio lp1, radio lp0, frames, frames clear", line);
}

void app_main(void)
{
    const esp_app_desc_t *app = esp_app_get_description();
#if CONFIG_STATION_RADIO_TX_ENABLE
    ESP_LOGW(TAG, "%s %s, LP0 station build: the radio MAY TRANSMIT, inside the LP0 protocol only", app->project_name,
             app->version);
#else
    ESP_LOGI(TAG, "%s %s, receive-only build: the radio never transmits", app->project_name, app->version);
#endif

    /* Power and pins first, then the radio, then what consumes its frames. */
    ESP_ERROR_CHECK(board_init());
    if (xTaskCreate(display_task, "display", 4096, NULL, tskIDLE_PRIORITY + 1, NULL) != pdPASS) {
        ESP_ERROR_CHECK(ESP_ERR_NO_MEM);
    }
    ESP_ERROR_CHECK(radio_init());
    ESP_ERROR_CHECK(frame_log_init());
    ESP_ERROR_CHECK(capture_init());
    ESP_ERROR_CHECK(transfer_serial_init(on_command));
    ESP_ERROR_CHECK(radio_start(RADIO_PROFILE_LP1_MONITOR));
#if CONFIG_STATION_RADIO_TX_ENABLE
    ESP_ERROR_CHECK(lp0_station_init(on_stored));
    /* The station's first purpose: once it has its key and its place, it is a station. */
    if (lp0_station_provisioned()) {
        ESP_ERROR_CHECK(lp0_station_begin());
    } else {
        ESP_LOGW(TAG, "no cluster key or place yet: listening only. Set them with \"lp0 key\" and \"lp0 place\"");
    }
#endif
    if (xTaskCreate(frame_task, "frames", FRAME_TASK_STACK_BYTES, NULL, tskIDLE_PRIORITY + 3, NULL) != pdPASS) {
        ESP_ERROR_CHECK(ESP_ERR_NO_MEM);
    }
}
