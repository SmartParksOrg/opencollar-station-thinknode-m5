/*
 * SX1262 radio: the HAL, the radio profiles and the RX task. The radio task is the
 * sole owner of the radio's SPI host.
 */

#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Start the component. A stub until M1 and M2: it logs and returns ESP_OK.
 */
esp_err_t radio_init(void);

#ifdef __cplusplus
}
#endif
