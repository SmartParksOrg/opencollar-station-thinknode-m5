/*
 * Board support for the Elecrow ThinkNode M5: pins, I/O expander, power rails and
 * PCB revision detection. Pin numbers live here and nowhere else.
 *
 * Stub: nothing is implemented until M1.
 */

#include "board.h"

#include "esp_log.h"

static const char *TAG = "board";

esp_err_t board_init(void)
{
    ESP_LOGW(TAG, "stub, not implemented until M1");
    return ESP_OK;
}
