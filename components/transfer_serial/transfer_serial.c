/*
 * Serial transfer: station lines out over USB serial, as defined in
 * protocol/serial.md. Later the framed command set.
 *
 * Stub: nothing is implemented until M2.
 */

#include "transfer_serial.h"

#include "esp_log.h"

static const char *TAG = "transfer_serial";

esp_err_t transfer_serial_init(void)
{
    ESP_LOGW(TAG, "stub, not implemented until M2");
    return ESP_OK;
}
