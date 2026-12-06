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

#include "board.h"
#include "capture.h"
#include "radio.h"
#include "transfer_serial.h"

static const char *TAG = "main";

void app_main(void)
{
    const esp_app_desc_t *app = esp_app_get_description();
    ESP_LOGI(TAG, "%s %s, M1 bring-up: the radio does not receive or transmit", app->project_name, app->version);

    /* Power and pins first, then the radio, then what consumes its frames. */
    ESP_ERROR_CHECK(board_init());
    ESP_ERROR_CHECK(radio_init());
    ESP_ERROR_CHECK(capture_init());
    ESP_ERROR_CHECK(transfer_serial_init());
}
