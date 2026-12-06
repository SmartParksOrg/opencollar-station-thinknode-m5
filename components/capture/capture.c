/*
 * Capture: turns a received frame and its metadata into one station line, as defined
 * in protocol/station-line.md. It never decodes a payload.
 *
 * Stub: nothing is implemented until M2.
 */

#include "capture.h"

#include "esp_log.h"

static const char *TAG = "capture";

esp_err_t capture_init(void)
{
    ESP_LOGW(TAG, "stub, not implemented until M2");
    return ESP_OK;
}
