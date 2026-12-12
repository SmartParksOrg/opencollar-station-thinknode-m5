/*
 * OpenCollar station for the Elecrow ThinkNode M5.
 *
 * The application entry: it starts the components in order and joins them. A frame goes
 * from the radio through capture to the serial port; main is the only place that knows
 * all three.
 *
 * The default firmware only receives. A firmware built with CONFIG_STATION_RADIO_TX_ENABLE
 * is also an LP0 station: it answers trackers and takes their offload. The same firmware can
 * be a tracker instead.
 */

#include <string.h>

#include "esp_app_desc.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "board.h"
#include "capture.h"
#include "control.h"
#include "control_ota.h"
#include "frame_log.h"
#include "heard.h"
#include "lp0_station.h"
#include "lp0_tracker.h"
#include "radio.h"
#include "nvs_flash.h"

#include "timekeeping.h"
#include "transfer_ble.h"
#include "transfer_serial.h"
#include "ui.h"

static const char *TAG = "main";

#define FRAME_TASK_STACK_BYTES 4096
#define COUNTERS_LOG_SECONDS   60

/*
 * The address a frame says it comes from, 0 when it is too short to hold one. Both kinds
 * carry it low byte first: a LoRaWAN uplink after its first byte, an LP0 frame after its
 * two marker bytes.
 */
static uint32_t sender_address(const radio_frame_t *frame)
{
    if (strcmp(frame->profile.mode, "lp1") == 0) {
        return frame->size < 12 ? 0
                                : (uint32_t)frame->data[1] | (uint32_t)frame->data[2] << 8 |
                                      (uint32_t)frame->data[3] << 16 | (uint32_t)frame->data[4] << 24;
    }
    return frame->size < 6 ? 0
                           : (uint32_t)frame->data[2] | (uint32_t)frame->data[3] << 8 |
                                 (uint32_t)frame->data[4] << 16 | (uint32_t)frame->data[5] << 24;
}

/*
 * A frame heard in a passive mode goes into the list of heard senders, under the address
 * it says it comes from, written high byte first as people read it.
 */
static void note_sender(const radio_frame_t *frame)
{
    const bool lp1 = strcmp(frame->profile.mode, "lp1") == 0;
    if (frame->size < (lp1 ? 12 : 6)) {
        return;
    }
    const uint32_t sender = sender_address(frame);
    const uint8_t address[4] = {(uint8_t)(sender >> 24), (uint8_t)(sender >> 16), (uint8_t)(sender >> 8), (uint8_t)sender};
    heard_note(lp1 ? HEARD_LP1_TRACKER : HEARD_LP0_SENDER, address, sizeof(address), frame->rssi_dbm, frame->snr_db);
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
        if (lp0_tracker_active()) {
            /* The tracker takes every event, and makes its own messages on its clock. */
            if (received) {
                if (frame.event == RADIO_EVENT_FRAME) {
                    ui_note_frame(sender_address(&frame), frame.rssi_dbm, frame.snr_db);
                }
                lp0_tracker_handle(&frame);
            }
            lp0_tracker_tick();
        } else if (lp0_station_active()) {
            /* The station takes every event; what it stores it also prints. */
            if (received) {
                if (frame.event == RADIO_EVENT_FRAME && frame.size >= 6) {
                    ui_note_frame(sender_address(&frame), frame.rssi_dbm, frame.snr_db);
                }
                lp0_station_handle(&frame);
            }
            lp0_station_tick();
        } else
#endif
        if (received && frame.event == RADIO_EVENT_FRAME) {
            ui_note_frame(sender_address(&frame), frame.rssi_dbm, frame.snr_db);
            note_sender(&frame);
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
    ui_note_stored();
    ESP_ERROR_CHECK(transfer_serial_write_line(line));
}
#endif

/* A line from the host goes to the commands; their replies go back the same way. */
static void serial_reply(const char *line, void *arg)
{
    ESP_ERROR_CHECK(transfer_serial_write_line(line));
}

static void on_serial_line(char *line)
{
    control_handle_line(line, serial_reply, NULL);
}

/* The same commands over Bluetooth, for a host that gave the code on the screen. */
static void ble_reply(const char *line, void *arg)
{
    transfer_ble_write_line(line);
}

static void on_ble_line(char *line)
{
    if (transfer_ble_unlocked()) {
        control_handle_line(line, ble_reply, NULL);
    } else {
        control_handle_locked_line(line, ble_reply, NULL, transfer_ble_try_code);
    }
}

/* The default settings partition: the radio calibration of Bluetooth is kept there. */
static void settings_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "the nvs partition holds nothing of this firmware; erasing it");
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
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
    settings_init();
    ESP_ERROR_CHECK(radio_init());
    ESP_ERROR_CHECK(frame_log_init());
    ESP_ERROR_CHECK(capture_init());
    ESP_ERROR_CHECK(transfer_serial_init(on_serial_line));
    ESP_ERROR_CHECK(radio_start(RADIO_PROFILE_LP1_MONITOR));
#if CONFIG_STATION_RADIO_TX_ENABLE
    ESP_ERROR_CHECK(lp0_station_init(on_stored));
    ESP_ERROR_CHECK(lp0_tracker_init(ui_battery_mv));
    if (lp0_tracker_wanted() && lp0_tracker_provisioned()) {
        /* A device that was a tracker when it stopped is one again. */
        ESP_ERROR_CHECK(lp0_tracker_begin());
    } else if (lp0_station_provisioned()) {
        /* The station's first purpose: once it has its key and its place, it is a station. */
        ESP_ERROR_CHECK(lp0_station_begin());
    } else {
        ESP_LOGW(TAG, "no cluster key or place yet: listening only. Set them with \"lp0 key\" and \"lp0 place\"");
    }
#endif
    /* Bluetooth is prepared and stays off until it is switched on at the station. */
    transfer_ble_init(on_ble_line, ui_show_code);
    /* The clock chip and GNSS, when they are there. */
    timekeeping_start(ui_battery_mv, ui_usb_power);
    /* The screen and the buttons last: they show what the others do. */
    ESP_ERROR_CHECK(ui_start());
    /* Bluetooth from the start, for a station that is set so (D118); the screen can show its code now. */
    ESP_ERROR_CHECK(transfer_ble_start());
    /* Everything started: a firmware that was just installed has proven itself. */
    control_ota_confirm_running_firmware();
    if (xTaskCreate(frame_task, "frames", FRAME_TASK_STACK_BYTES, NULL, tskIDLE_PRIORITY + 3, NULL) != pdPASS) {
        ESP_ERROR_CHECK(ESP_ERR_NO_MEM);
    }
}
