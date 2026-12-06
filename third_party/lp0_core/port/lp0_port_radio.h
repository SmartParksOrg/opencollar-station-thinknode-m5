/*
 * The radio and settings types the LP0 core's timing, profile and channel plan use, without
 * the LR11xx driver, the Semtech modem or Zephyr. This file is this repository's own work
 * (MIT). It keeps the names the collar firmware uses, so the firmware's files compile as
 * they are; the numbers are the public codes of those drivers, which trackers and stations
 * share over the air and in their settings.
 *
 * The station's radio is an SX1262. Its LoRa bandwidth, coding rate, header and CRC codes
 * are the same as the LR11xx codes below.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lp0_crypto.h"
#include "lp0_port.h"
#include "lp0_signal.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef MAX
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#endif

/* Build-time constants of the firmware (its Kconfig defaults at the commit in LICENSING.md).
   Trackers and stations must use the same values: both derive the wake preamble from them. */
#define CONFIG_LP0_TIMING_MARGIN_MS        50
#define CONFIG_LP0_RX_SETUP_MARGIN_MS      20
#define CONFIG_LP0_CAD_SLEEP_MS            240
#define CONFIG_LP0_CAD_WAKE_GUARD_MS       15
#define CONFIG_LP0_CHANNEL_GUARD_PERCENT   50
#define LP0_LR_TX_OUTPUT_POWER_DBM         22

/* LoRa parameter codes. */
typedef enum {
    LR11XX_RADIO_LORA_SF5 = 0x05,
    LR11XX_RADIO_LORA_SF6 = 0x06,
    LR11XX_RADIO_LORA_SF7 = 0x07,
    LR11XX_RADIO_LORA_SF8 = 0x08,
    LR11XX_RADIO_LORA_SF9 = 0x09,
    LR11XX_RADIO_LORA_SF10 = 0x0A,
    LR11XX_RADIO_LORA_SF11 = 0x0B,
    LR11XX_RADIO_LORA_SF12 = 0x0C,
} lr11xx_radio_lora_sf_t;

typedef enum {
    LR11XX_RADIO_LORA_BW_125 = 0x04,
    LR11XX_RADIO_LORA_BW_250 = 0x05,
    LR11XX_RADIO_LORA_BW_500 = 0x06,
} lr11xx_radio_lora_bw_t;

typedef enum {
    LR11XX_RADIO_LORA_CR_4_5 = 0x01,
    LR11XX_RADIO_LORA_CR_4_6 = 0x02,
    LR11XX_RADIO_LORA_CR_4_7 = 0x03,
    LR11XX_RADIO_LORA_CR_4_8 = 0x04,
    LR11XX_RADIO_LORA_CR_LI_4_5 = 0x05,
    LR11XX_RADIO_LORA_CR_LI_4_6 = 0x06,
    LR11XX_RADIO_LORA_CR_LI_4_8 = 0x07,
} lr11xx_radio_lora_cr_t;

typedef enum {
    LR11XX_RADIO_LORA_PKT_EXPLICIT = 0x00,
    LR11XX_RADIO_LORA_PKT_IMPLICIT = 0x01,
} lr11xx_radio_lora_pkt_len_modes_t;

typedef enum {
    LR11XX_RADIO_LORA_CRC_OFF = 0x00,
    LR11XX_RADIO_LORA_CRC_ON = 0x01,
} lr11xx_radio_lora_crc_t;

typedef enum {
    LR11XX_RADIO_LORA_IQ_STANDARD = 0x00,
    LR11XX_RADIO_LORA_IQ_INVERTED = 0x01,
} lr11xx_radio_lora_iq_t;

typedef struct {
    lr11xx_radio_lora_sf_t sf;
    lr11xx_radio_lora_bw_t bw;
    lr11xx_radio_lora_cr_t cr;
    uint8_t ldro;
} lr11xx_radio_mod_params_lora_t;

typedef struct {
    uint16_t preamble_len_in_symb;
    lr11xx_radio_lora_pkt_len_modes_t header_type;
    uint8_t pld_len_in_bytes;
    lr11xx_radio_lora_crc_t crc;
    lr11xx_radio_lora_iq_t iq;
} lr11xx_radio_pkt_params_lora_t;

/** The PHY of one LP0 link. The station has standard LoRa only, no LR-FHSS. */
struct lp0_communication_params {
    struct {
        lr11xx_radio_mod_params_lora_t mod_params;
        lr11xx_radio_pkt_params_lora_t pkt_params;
    } lr_standard;
};

/** Bandwidth in Hz, or 0 for a code the station does not have. */
uint32_t lr11xx_radio_get_lora_bw_in_hz(lr11xx_radio_lora_bw_t bw);

/** The time on air of a LoRa frame, in seconds, is this number divided by the bandwidth in Hz. */
uint32_t lr11xx_radio_get_lora_time_on_air_numerator(const lr11xx_radio_pkt_params_lora_t *pkt,
                                                     const lr11xx_radio_mod_params_lora_t *mod);

/**
 * Non-NULL when the board can send at this frequency and power. The firmware asks its LR11xx
 * board file; here the answer is the range of the SX1262: 150 to 960 MHz, -9 to +22 dBm.
 * What a region allows is checked elsewhere.
 */
const void *lr11xx_board_get_pa_pwr_cfg(uint32_t frequency_hz, int8_t power_dbm);

/* Region codes of the Semtech modem, as stored in a tracker's settings. */
enum {
    SMTC_MODEM_REGION_EU_868 = 1,
    SMTC_MODEM_REGION_AS_923_GRP1 = 2,
    SMTC_MODEM_REGION_US_915 = 3,
    SMTC_MODEM_REGION_AU_915 = 4,
    SMTC_MODEM_REGION_CN_470 = 5,
    SMTC_MODEM_REGION_WW2G4 = 6,
    SMTC_MODEM_REGION_AS_923_GRP2 = 7,
    SMTC_MODEM_REGION_AS_923_GRP3 = 8,
    SMTC_MODEM_REGION_IN_865 = 9,
    SMTC_MODEM_REGION_KR_920 = 10,
    SMTC_MODEM_REGION_RU_864 = 11,
    SMTC_MODEM_REGION_CN_470_RP_1_0 = 12,
    SMTC_MODEM_REGION_AS_923_GRP4 = 13,
};

/**
 * The LP0 settings the channel plan reads. The firmware's snapshot holds much more (payload
 * credentials, GPS and S-band choices); a station has none of that. The fields keep the
 * firmware's names and meaning.
 */
struct lp0_settings_snapshot {
    struct lp0_signal_policy signal; /**< Channel checks before and during a visit. */
    struct lp0_link_key link; /**< Cluster master key and address. */
    uint8_t eui[8];
    uint8_t node[5];          /**< [0] role, 2 = station; [1] station id; [2] station count;
                                   [3] 1 = channel bounds from the region. */
    uint8_t radio[4];         /**< [0] spreading factor, [1] bandwidth code, [2] coding rate. */
    uint8_t lr_region;        /**< SMTC_MODEM_REGION_* */
    uint32_t tx_hz;           /**< Discovery frequency, tracker to station. */
    uint32_t rx_hz;           /**< Discovery frequency, station to tracker. */
};

#ifdef __cplusplus
}
#endif
