/*
 * OpenCollar station for the Elecrow ThinkNode M5.
 *
 * The application entry: it starts the components in order and does nothing else.
 * M1: the board is powered and the SX1262 is asked to answer. capture and
 * transfer_serial are stubs until M2, see ROADMAP.md.
 */

#include "esp_app_desc.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "board.h"
#include "capture.h"
#include "display.h"
#include "radio.h"
#include "transfer_serial.h"

static const char *TAG = "main";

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

void app_main(void)
{
    const esp_app_desc_t *app = esp_app_get_description();
    ESP_LOGI(TAG, "%s %s, M1 bring-up: the radio does not receive or transmit", app->project_name, app->version);

    /* Power and pins first, then the radio, then what consumes its frames. */
    ESP_ERROR_CHECK(board_init());
    if (xTaskCreate(display_task, "display", 4096, NULL, tskIDLE_PRIORITY + 1, NULL) != pdPASS) {
        ESP_ERROR_CHECK(ESP_ERR_NO_MEM);
    }
    ESP_ERROR_CHECK(radio_init());
    ESP_ERROR_CHECK(capture_init());
    ESP_ERROR_CHECK(transfer_serial_init());
}
