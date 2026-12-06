/** @file lp0_profile.c
 *
 * Origin: smartparks-opencollar-edge-fw, branch fix/existing-lp0-implementation,
 * commit 891dc4ae5ebc1a5a88701872051a4c5cbe2c447e, path app/src/lp0/lp0_profile.c.
 * Reused and published with the agreement of the rights holders (Tim van Dam, Smart Parks,
 * 2026-12-06); see LICENSING.md.
 * Changed for this repository: the Zephyr, LR11xx and firmware library includes replaced by
 * lp0_port_radio.h; nothing else.
 * @brief Prepare validated sub-GHz offload profiles without changing radio or persistent state.
 * @copyright (c) 2026 DEWESoft RealTime. All rights reserved.
 */

#include "lp0_profile.h"

#include <errno.h>

bool lp0_profile_equal(const struct lp0_codec_profile *left, const struct lp0_codec_profile *right)
{
	return left != NULL && right != NULL && left->frequency_hz == right->frequency_hz &&
	       left->preamble_symbols == right->preamble_symbols &&
	       left->bandwidth == right->bandwidth &&
	       left->spreading_factor == right->spreading_factor &&
	       left->coding_rate == right->coding_rate && left->power_dbm == right->power_dbm &&
	       left->sync_word == right->sync_word;
}

int32_t lp0_profile_prepare(const struct lp0_codec_profile *profile,
			    struct lp0_profile_prepared *prepared)
{
	if (profile == NULL || prepared == NULL || profile->spreading_factor < 5U ||
	    profile->spreading_factor > 12U || profile->bandwidth > 2U ||
	    profile->coding_rate < 1U || profile->coding_rate > 4U ||
	    profile->preamble_symbols == 0U || profile->preamble_symbols > 65500U) {
		return -EINVAL;
	}
	static const lr11xx_radio_lora_bw_t bandwidths[] = {
		LR11XX_RADIO_LORA_BW_125, LR11XX_RADIO_LORA_BW_250, LR11XX_RADIO_LORA_BW_500};
	uint32_t bandwidth = lr11xx_radio_get_lora_bw_in_hz(bandwidths[profile->bandwidth]);
	if (profile->frequency_hz < 150000000U + bandwidth / 2U ||
	    profile->frequency_hz > 960000000U - bandwidth / 2U ||
	    lr11xx_board_get_pa_pwr_cfg(profile->frequency_hz, profile->power_dbm) == NULL) {
		return -ENOTSUP;
	}
	struct lp0_profile_prepared result = {0};
	result.params.lr_standard.mod_params = (lr11xx_radio_mod_params_lora_t){
		.sf = profile->spreading_factor,
		.bw = bandwidths[profile->bandwidth],
		.cr = profile->coding_rate,
		.ldro = (UINT64_C(1) << profile->spreading_factor) * 1000U >=
			(uint64_t)bandwidth * 16U};
	result.params.lr_standard.pkt_params =
		(lr11xx_radio_pkt_params_lora_t){.preamble_len_in_symb = profile->preamble_symbols,
						 .header_type = LR11XX_RADIO_LORA_PKT_EXPLICIT,
						 .crc = LR11XX_RADIO_LORA_CRC_ON,
						 .iq = LR11XX_RADIO_LORA_IQ_STANDARD};
	int32_t err =
		lp0_airtime_ms(&result.params, false, LORA_MAX_FRAME_SIZE, &result.max_airtime_ms);
	if (err == 0) {
		*prepared = result;
	}
	return err;
}

/**
 * @brief Validate one exact qualified entry and prepare its hardware representation.
 * @param channel Required channel table entry, with inclusive nominal spectrum limits.
 * @param[out] prepared Required destination, written only on success.
 * @retval 0 The complete profile fits the qualified limits and the sub-GHz radio path.
 * @retval -EINVAL Qualified limits are malformed or the profile shape is invalid.
 * @retval -EACCES Occupied spectrum crosses a qualified edge.
 * @return A negative hardware or airtime error.
 */
static int32_t prv_channel_prepare(const struct lp0_profile_channel *channel,
				   struct lp0_profile_prepared *prepared)
{
	if (channel->lower_hz == 0U || channel->lower_hz >= channel->upper_hz) {
		return -EINVAL;
	}
	struct lp0_profile_prepared result;
	int32_t err = lp0_profile_prepare(&channel->profile, &result);
	if (err != 0) {
		return err;
	}
	uint32_t half_bw =
		lr11xx_radio_get_lora_bw_in_hz(result.params.lr_standard.mod_params.bw) / 2U;
	if (channel->profile.frequency_hz - half_bw < channel->lower_hz ||
	    channel->profile.frequency_hz + half_bw > channel->upper_hz) {
		return -EACCES;
	}
	*prepared = result;
	return 0;
}

int32_t lp0_profile_admit(const struct lp0_codec_profile *profile,
			  const struct lp0_profile_channel *channels, uint16_t count,
			  struct lp0_profile_prepared *prepared)
{
	if (profile == NULL || channels == NULL || count == 0U || prepared == NULL) {
		return -EINVAL;
	}
	for (uint32_t i = 0U; i < count; ++i) {
		if (lp0_profile_equal(profile, &channels[i].profile) == true) {
			return prv_channel_prepare(&channels[i], prepared);
		}
	}
	return -EACCES;
}

int32_t lp0_profile_candidate(const struct lp0_profile_channel *channels, uint16_t count,
			      uint8_t station_id, uint16_t retry_index,
			      struct lp0_codec_profile *candidate, uint16_t *next_retry_index)
{
	if (channels == NULL || count == 0U || station_id == UINT8_MAX || candidate == NULL ||
	    next_retry_index == NULL) {
		return -EINVAL;
	}
	uint32_t offset = retry_index % count;
	uint32_t index = ((uint32_t)station_id + offset) % count;
	struct lp0_profile_prepared prepared;
	int32_t err = prv_channel_prepare(&channels[index], &prepared);
	if (err == 0) {
		*candidate = channels[index].profile;
		*next_retry_index = (offset + 1U) % count;
	}
	return err;
}
