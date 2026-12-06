/** @file lp0_timing.c
 *
 * Origin: smartparks-opencollar-edge-fw, branch fix/existing-lp0-implementation,
 * commit 891dc4ae5ebc1a5a88701872051a4c5cbe2c447e, path lib/lp0_communication/lp0_timing.c.
 * Reused and published with the agreement of the rights holders (Tim van Dam, Smart Parks,
 * 2026-12-06); see LICENSING.md.
 * Changed for this repository: the Zephyr, LR11xx and firmware library includes replaced by
 * lp0_port_radio.h, and the LR-FHSS branch of lp0_airtime_ms() returns -EINVAL: the station
 * has standard LoRa only.
 *
 * @brief Calculate LP0 frame airtime and station discovery response slot timing.
 *
 * @par
 * COPYRIGHT NOTICE: (c) 2026 Irnas. All rights reserved.
 */

#include "lp0_timing.h"

#include "lp0_port_radio.h"

#include <errno.h>

/**
 * @brief Calculate frame airtime without modifying the supplied PHY parameters.
 *
 * @param[in] params Modulation and packet parameters for the selected PHY.
 * @param[in] fhss True to use the FHSS union member; false for standard LoRa.
 * @param[in] frame_len Complete frame length in bytes, including protocol overhead, from 0 to 255.
 * @param[out] airtime_ms Calculated airtime in milliseconds; written only on success.
 *
 * @warning The result excludes the timing margin; FHSS frames must also fit the radio's coded
 * frame-size limit. This calculation does not validate all hardware configuration settings.
 *
 * @retval 0 Airtime was calculated successfully.
 * @retval -EINVAL A pointer, PHY setting or frame length is invalid for the selected PHY.
 * @retval -ERANGE Airtime plus the configured timing margin exceeds the radio timer limit.
 */
int lp0_airtime_ms(const struct lp0_communication_params *params, bool fhss, size_t frame_len,
		   uint32_t *airtime_ms)
{
	if (params == NULL || airtime_ms == NULL || frame_len > LORA_MAX_FRAME_SIZE) {
		return -EINVAL;
	}
	uint32_t duration;
	if (fhss) {
		/* The station's radio has no LR-FHSS. */
		return -EINVAL;
	} else {
		const lr11xx_radio_mod_params_lora_t *mod = &params->lr_standard.mod_params;
		lr11xx_radio_pkt_params_lora_t pkt = params->lr_standard.pkt_params;
		if (mod->sf < LR11XX_RADIO_LORA_SF5 || mod->sf > LR11XX_RADIO_LORA_SF12 ||
		    mod->cr < LR11XX_RADIO_LORA_CR_4_5 || mod->cr > LR11XX_RADIO_LORA_CR_LI_4_8 ||
		    mod->ldro > 1 || lr11xx_radio_get_lora_bw_in_hz(mod->bw) == 0 ||
		    pkt.header_type > LR11XX_RADIO_LORA_PKT_IMPLICIT ||
		    pkt.crc > LR11XX_RADIO_LORA_CRC_ON || pkt.preamble_len_in_symb > 65500) {
			return -EINVAL;
		}
		pkt.pld_len_in_bytes = frame_len;
		/* Avoid the driver's uint32_t multiplication overflowing for long frames. */
		uint64_t numerator =
			(uint64_t)lr11xx_radio_get_lora_time_on_air_numerator(&pkt, mod) * 1000;
		uint32_t bw = lr11xx_radio_get_lora_bw_in_hz(mod->bw);
		uint64_t ms = (numerator + bw - 1) / bw;
		if (ms > LP0_RADIO_MAX_TIMEOUT_MS) {
			return -ERANGE;
		}
		duration = ms;
	}
	if (duration > LP0_RADIO_MAX_TIMEOUT_MS - CONFIG_LP0_TIMING_MARGIN_MS) {
		return -ERANGE;
	}
	*airtime_ms = duration;
	return 0;
}

int lp0_slot_delay_ms(uint32_t interval_ms, uint8_t station_id, uint8_t station_count,
		      uint32_t airtime_ms, uint32_t *delay_ms)
{
	return lp0_slot_delay_with_preparation_ms(interval_ms, station_id, station_count,
						  airtime_ms, 0U, delay_ms);
}

int32_t lp0_discovery_interval_ms(uint32_t minimum_ms, uint8_t station_count, uint32_t airtime_ms,
				  uint32_t preparation_ms, uint32_t *interval_ms)
{
	if (interval_ms == NULL || airtime_ms == 0U || airtime_ms > LP0_RADIO_MAX_TIMEOUT_MS) {
		return -EINVAL;
	}
	uint32_t count = MAX(1U, station_count);
	uint64_t required = preparation_ms +
			    (uint64_t)count * (airtime_ms + 2U * CONFIG_LP0_RX_SETUP_MARGIN_MS);
	if (required > UINT32_MAX) {
		return -ERANGE;
	}
	*interval_ms = MAX(minimum_ms, (uint32_t)required);
	return 0;
}

int32_t lp0_slot_delay_with_preparation_ms(uint32_t interval_ms, uint8_t station_id,
					   uint8_t station_count, uint32_t airtime_ms,
					   uint32_t preparation_ms, uint32_t *delay_ms)
{
	uint32_t count = MAX(1U, station_count);
	if (delay_ms == NULL || station_id >= count || interval_ms == 0U || airtime_ms == 0U ||
	    airtime_ms > LP0_RADIO_MAX_TIMEOUT_MS) {
		return -EINVAL;
	}
	if (preparation_ms >= interval_ms) {
		return -ERANGE;
	}
	uint32_t width = (interval_ms - preparation_ms) / count;
	if ((uint64_t)airtime_ms + 2U * CONFIG_LP0_RX_SETUP_MARGIN_MS > width) {
		return -ERANGE;
	}
	*delay_ms = preparation_ms + station_id * width + CONFIG_LP0_RX_SETUP_MARGIN_MS;
	return 0;
}

int64_t lp0_discovery_retry_at_ms(int64_t ping_done_ms, uint32_t reservation_ms,
				  int64_t cleanup_done_ms, uint32_t minimum_retry_ms,
				  uint8_t failures, uint32_t random)
{
	uint8_t exponent = failures > 0U ? MIN(failures - 1U, 3U) : 0U;
	uint64_t range = (uint64_t)MAX(reservation_ms, minimum_retry_ms) << exponent;
	uint32_t bound = (uint32_t)MIN(range, (uint64_t)UINT32_MAX - 1U);
	return MAX(ping_done_ms + reservation_ms, cleanup_done_ms + minimum_retry_ms) +
	       random % (bound + 1U);
}

/**
 * @brief Read the LoRa spreading factor and bandwidth used for symbol timing.
 * @param[in] params Non-NULL standard-LoRa PHY.
 * @param[out] sf_shift Spreading factor, used as the symbol-length shift.
 * @param[out] bandwidth_hz Bandwidth in Hz.
 * @retval 0 Both values are valid.
 * @retval -EINVAL The spreading factor or bandwidth is invalid.
 */
static int32_t prv_symbol_shape(const struct lp0_communication_params *params, uint8_t *sf_shift,
				uint32_t *bandwidth_hz)
{
	const lr11xx_radio_mod_params_lora_t *mod = &params->lr_standard.mod_params;
	*bandwidth_hz = lr11xx_radio_get_lora_bw_in_hz(mod->bw);
	*sf_shift = mod->sf;
	if (*bandwidth_hz == 0U || mod->sf < LR11XX_RADIO_LORA_SF5 ||
	    mod->sf > LR11XX_RADIO_LORA_SF12) {
		return -EINVAL;
	}
	return 0;
}

/**
 * @brief Convert whole symbols to radio timer steps, rounding upward.
 * @param symbols Symbol count.
 * @param sf_shift Spreading factor.
 * @param bandwidth_hz Nonzero bandwidth in Hz.
 * @return Duration in 32.768 kHz steps.
 */
static uint64_t prv_symbol_steps(uint32_t symbols, uint8_t sf_shift, uint32_t bandwidth_hz)
{
	uint64_t numerator = ((uint64_t)symbols << sf_shift) * 32768U;
	return (numerator + bandwidth_hz - 1U) / bandwidth_hz;
}

int32_t lp0_wake_preamble_symbols(const struct lp0_communication_params *params, uint16_t *symbols)
{
	if (params == NULL || symbols == NULL) {
		return -EINVAL;
	}
	uint8_t sf_shift;
	uint32_t bandwidth_hz;
	int32_t err = prv_symbol_shape(params, &sf_shift, &bandwidth_hz);
	if (err != 0) {
		return err;
	}
	/* Symbols spanning sleep and wake guard: ceil(span * BW / 2^SF). */
	uint64_t span =
		(uint64_t)(CONFIG_LP0_CAD_SLEEP_MS + CONFIG_LP0_CAD_WAKE_GUARD_MS) * bandwidth_hz;
	uint64_t divisor = (uint64_t)1000U << sf_shift;
	uint64_t count =
		(span + divisor - 1U) / divisor + LP0_CAD_LISTEN_SYMBOLS + LP0_CAD_LOCK_SYMBOLS;
	if (count > 65500U) {
		return -ERANGE;
	}
	*symbols = (uint16_t)count;
	return 0;
}

int32_t lp0_cad_listen_timing(const struct lp0_communication_params *params,
			      struct lp0_cad_timing *timing)
{
	if (timing == NULL) {
		return -EINVAL;
	}
	uint16_t symbols;
	int32_t err = lp0_wake_preamble_symbols(params, &symbols);
	if (err != 0) {
		return err;
	}
	uint8_t sf_shift;
	uint32_t bandwidth_hz;
	/* Cannot fail: lp0_wake_preamble_symbols() already validated the same fields. */
	(void)prv_symbol_shape(params, &sf_shift, &bandwidth_hz);
	uint64_t cad = prv_symbol_steps(LP0_CAD_LISTEN_SYMBOLS + 2U, sf_shift, bandwidth_hz);
	uint64_t rx = prv_symbol_steps(symbols, sf_shift, bandwidth_hz) +
		      ((uint64_t)CONFIG_LP0_TIMING_MARGIN_MS * 32768U + 999U) / 1000U;
	uint64_t sleep = ((uint64_t)CONFIG_LP0_CAD_SLEEP_MS * 32768U + 999U) / 1000U;
	if (cad >= LP0_RX_CONTINUOUS || rx >= LP0_RX_CONTINUOUS || sleep >= LP0_RX_CONTINUOUS) {
		return -ERANGE;
	}
	timing->cad_steps = (uint32_t)cad;
	timing->sleep_steps = (uint32_t)sleep;
	timing->rx_timeout_steps = (uint32_t)rx;
	return 0;
}
