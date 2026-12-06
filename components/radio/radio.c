/*
 * SX1262 radio: the HAL, the radio profiles and the RX task. The radio task is the
 * sole owner of the radio's SPI host.
 *
 * Stub: nothing is implemented until M1 and M2.
 */

#include "radio.h"

#include "esp_log.h"
#include "sdkconfig.h"

static const char *TAG = "radio";

/*
 * The radio must not transmit in M1 to M3 (docs/decisions.md, D2 and D13). There is no
 * transmit code in this tree, so a build that asks for it is a mistake.
 */
#if CONFIG_STATION_RADIO_TX_ENABLE
#error "CONFIG_STATION_RADIO_TX_ENABLE is on, but the station must not transmit before M4."
#endif

esp_err_t radio_init(void)
{
    ESP_LOGW(TAG, "stub, not implemented until M1 and M2");
    return ESP_OK;
}
