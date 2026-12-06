/*
 * LoRa arithmetic for the LP0 core, in place of the LR11xx driver. This repository's own
 * work (MIT), written from the time-on-air formula in the SX1261/2 datasheet, section 6.1.4.
 */

#include "lp0_port_radio.h"

uint32_t lr11xx_radio_get_lora_bw_in_hz(lr11xx_radio_lora_bw_t bw)
{
    switch (bw) {
    case LR11XX_RADIO_LORA_BW_125:
        return 125000;
    case LR11XX_RADIO_LORA_BW_250:
        return 250000;
    case LR11XX_RADIO_LORA_BW_500:
        return 500000;
    default:
        return 0;
    }
}

uint32_t lr11xx_radio_get_lora_time_on_air_numerator(const lr11xx_radio_pkt_params_lora_t *pkt,
                                                     const lr11xx_radio_mod_params_lora_t *mod)
{
    const int32_t sf = (int32_t)mod->sf;
    /* The long interleaver codes 5, 6 and 7 stand for 4/5, 4/6 and 4/8. */
    static const int32_t CODED_BITS[] = {0, 5, 6, 7, 8, 5, 6, 8};
    const int32_t coded_bits = CODED_BITS[mod->cr & 0x07];
    const bool short_sf = sf <= 6;

    int32_t bits = 8 * (int32_t)pkt->pld_len_in_bytes + (pkt->crc == LR11XX_RADIO_LORA_CRC_ON ? 16 : 0) - 4 * sf +
                   (pkt->header_type == LR11XX_RADIO_LORA_PKT_EXPLICIT ? 20 : 0) + (short_sf ? 0 : 8);
    if (bits < 0) {
        bits = 0;
    }
    const int32_t bits_per_block = 4 * (sf - (mod->ldro && !short_sf ? 2 : 0));
    const int32_t payload_symbols = ((bits + bits_per_block - 1) / bits_per_block) * coded_bits;

    /* Preamble, sync word (4.25 symbols, 6.25 for SF5 and SF6) and the 8 header symbols, in
       quarter symbols; a quarter symbol lasts 2^(SF-2) / bandwidth seconds. */
    const uint32_t quarter_symbols =
        4u * ((uint32_t)pkt->preamble_len_in_symb + 8u + (uint32_t)payload_symbols) + (short_sf ? 25u : 17u);
    return quarter_symbols << (sf - 2);
}

const void *lr11xx_board_get_pa_pwr_cfg(uint32_t frequency_hz, int8_t power_dbm)
{
    static const uint8_t SUPPORTED = 1;
    if (frequency_hz < 150000000u || frequency_hz > 960000000u || power_dbm < -9 || power_dbm > 22) {
        return NULL;
    }
    return &SUPPORTED;
}
