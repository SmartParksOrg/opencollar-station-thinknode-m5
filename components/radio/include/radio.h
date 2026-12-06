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
 * M1: reset the SX1262 and prove that it answers on SPI. Reads the status and the
 * version string, and leaves the chip in standby. It does not configure the radio,
 * does not receive and cannot transmit. Call after board_init().
 *
 * Returns ESP_ERR_TIMEOUT when BUSY stays high and ESP_ERR_NOT_FOUND when what answers
 * is not an SX126x in standby.
 */
esp_err_t radio_init(void);

#ifdef __cplusplus
}
#endif
