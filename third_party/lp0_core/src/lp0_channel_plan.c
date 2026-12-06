/** @file lp0_channel_plan.c
 *
 * Origin: smartparks-opencollar-edge-fw, branch fix/existing-lp0-implementation,
 * commit 891dc4ae5ebc1a5a88701872051a4c5cbe2c447e, path app/src/lp0/lp0_channel_plan.c.
 * Reused and published with the agreement of the rights holders (Tim van Dam, Smart Parks,
 * 2026-12-06); see LICENSING.md.
 * Changed for this repository: the Zephyr, LR11xx and firmware library includes replaced by
 * lp0_port_radio.h; nothing else.
 * @brief Derive fixed LP0 channel assignments from a regional or full sub-GHz span.
 * @copyright (c) 2026 DEWESoft RealTime. All rights reserved.
 */

#include "lp0_channel_plan.h"

#include <errno.h>
#include <stdbool.h>

/**
 * @brief Copy the pinned modem region's sub-GHz frequency bounds.
 * @param region Configured lr_region value; WW2G4 and unknown values are unsupported.
 * @param[out] lower_hz Required lower-bound destination, written only on success.
 * @param[out] upper_hz Required upper-bound destination, written only on success.
 * @retval 0 Both bounds were copied from the SWL2001 v1.5.0 regional definitions.
 * @retval -ENOTSUP The region has no supported sub-GHz span.
 */
static int32_t prv_region_bounds(uint8_t region, uint32_t *lower_hz, uint32_t *upper_hz)
{
	uint32_t lower, upper;

	switch (region) {
	case SMTC_MODEM_REGION_EU_868:
		lower = 863000000U;
		upper = 870000000U;
		break;
	case SMTC_MODEM_REGION_AS_923_GRP1:
	case SMTC_MODEM_REGION_AU_915:
		lower = 915000000U;
		upper = 928000000U;
		break;
	case SMTC_MODEM_REGION_US_915:
		lower = 902000000U;
		upper = 928000000U;
		break;
	case SMTC_MODEM_REGION_CN_470:
	case SMTC_MODEM_REGION_CN_470_RP_1_0:
		lower = 470000000U;
		upper = 510000000U;
		break;
	case SMTC_MODEM_REGION_AS_923_GRP2:
		lower = 920000000U;
		upper = 923000000U;
		break;
	case SMTC_MODEM_REGION_AS_923_GRP3:
		lower = 915000000U;
		upper = 921000000U;
		break;
	case SMTC_MODEM_REGION_IN_865:
		lower = 865000000U;
		upper = 867000000U;
		break;
	case SMTC_MODEM_REGION_KR_920:
		lower = 920900000U;
		upper = 923300000U;
		break;
	case SMTC_MODEM_REGION_RU_864:
		lower = 864000000U;
		upper = 870000000U;
		break;
	case SMTC_MODEM_REGION_AS_923_GRP4:
		lower = 917000000U;
		upper = 920000000U;
		break;
	case SMTC_MODEM_REGION_WW2G4:
	default:
		return -ENOTSUP;
	}
	*lower_hz = lower;
	*upper_hz = upper;
	return 0;
}

/**
 * @brief Test a center against both captured discovery frequencies.
 * @param plan Required plan with nonzero spacing and captured discovery centers.
 * @param center_hz Candidate center inside the prepared grid, in Hz.
 * @return True when both center distances are at least the plan spacing; false otherwise.
 */
static bool prv_discovery_clear(const struct lp0_channel_plan *plan, uint32_t center_hz)
{
	uint32_t tx_distance = center_hz >= plan->discovery_tx_hz
				       ? center_hz - plan->discovery_tx_hz
				       : plan->discovery_tx_hz - center_hz;
	uint32_t rx_distance = center_hz >= plan->discovery_rx_hz
				       ? center_hz - plan->discovery_rx_hz
				       : plan->discovery_rx_hz - center_hz;

	return tx_distance >= plan->spacing_hz && rx_distance >= plan->spacing_hz;
}

int32_t lp0_channel_plan_prepare(const struct lp0_settings_snapshot *settings,
				 struct lp0_channel_plan *plan)
{
	if (settings == NULL || plan == NULL || settings->node[3] > 1U) {
		return -EINVAL;
	}
	struct lp0_channel_plan result = {
		.profile = {.preamble_symbols = 8U,
			    .spreading_factor = settings->radio[0],
			    .coding_rate = settings->radio[2],
			    .power_dbm = LP0_LR_TX_OUTPUT_POWER_DBM,
			    .sync_word = 0x34U},
		.lower_hz = 863000000U,
		.upper_hz = 923000000U,
		.discovery_tx_hz = settings->tx_hz,
		.discovery_rx_hz = settings->rx_hz,
		.station_count = MAX(1U, settings->node[2]),
	};
	uint32_t bandwidth;

	switch (settings->radio[1]) {
	case LR11XX_RADIO_LORA_BW_125:
		result.profile.bandwidth = 0U;
		bandwidth = 125000U;
		break;
	case LR11XX_RADIO_LORA_BW_250:
		result.profile.bandwidth = 1U;
		bandwidth = 250000U;
		break;
	case LR11XX_RADIO_LORA_BW_500:
		result.profile.bandwidth = 2U;
		bandwidth = 500000U;
		break;
	default:
		return -ENOTSUP;
	}
	if (settings->node[3] == 1U) {
		int32_t err =
			prv_region_bounds(settings->lr_region, &result.lower_hz, &result.upper_hz);
		if (err != 0) {
			return err;
		}
	}
	uint64_t spacing = (uint64_t)bandwidth * (100U + CONFIG_LP0_CHANNEL_GUARD_PERCENT) / 100U;
	spacing = (spacing / 1000U + 1U) * 1000U;
	if (spacing > UINT32_MAX) {
		return -ERANGE;
	}
	uint32_t half_bw = (bandwidth + 1U) / 2U;
	uint64_t first = (((uint64_t)result.lower_hz + half_bw + 999U) / 1000U) * 1000U;
	if (first + half_bw > result.upper_hz) {
		return -ENOSPC;
	}
	uint64_t count = 1U + (result.upper_hz - half_bw - first) / spacing;
	if (count > UINT16_MAX) {
		return -ERANGE;
	}
	result.spacing_hz = (uint32_t)spacing;
	result.first_hz = (uint32_t)first;
	result.grid_count = (uint16_t)count;
	result.profile.frequency_hz = result.first_hz;
	struct lp0_profile_prepared prepared;
	int32_t err = lp0_profile_prepare(&result.profile, &prepared);
	if (err != 0) {
		return err;
	}
	for (uint16_t i = 0U; i < result.grid_count; ++i) {
		uint32_t center = result.first_hz + (uint32_t)i * result.spacing_hz;
		if (prv_discovery_clear(&result, center) == true) {
			++result.channel_count;
		}
	}
	if (result.channel_count == 0U) {
		return -ENOSPC;
	}
	*plan = result;
	return 0;
}

int32_t lp0_channel_plan_select(const struct lp0_channel_plan *plan, uint8_t station_id,
				struct lp0_codec_profile *profile)
{
	if (plan == NULL || profile == NULL || station_id == UINT8_MAX ||
	    station_id >= plan->station_count || plan->channel_count == 0U ||
	    plan->channel_count > plan->grid_count || plan->spacing_hz == 0U ||
	    plan->first_hz < plan->lower_hz || plan->first_hz > plan->upper_hz) {
		return -EINVAL;
	}
	uint16_t remaining = station_id % plan->channel_count;
	for (uint16_t i = 0U; i < plan->grid_count; ++i) {
		uint64_t center = (uint64_t)plan->first_hz + (uint64_t)i * plan->spacing_hz;
		if (center > plan->upper_hz) {
			return -EINVAL;
		}
		if (prv_discovery_clear(plan, (uint32_t)center) == false) {
			continue;
		}
		if (remaining > 0U) {
			--remaining;
			continue;
		}
		struct lp0_codec_profile result = plan->profile;
		struct lp0_profile_prepared prepared;
		result.frequency_hz = (uint32_t)center;
		int32_t err = lp0_profile_prepare(&result, &prepared);
		if (err == 0) {
			*profile = result;
		}
		return err;
	}
	return -EINVAL;
}

int32_t lp0_channel_plan_admit(const struct lp0_channel_plan *plan, uint8_t station_id,
			       const struct lp0_codec_profile *profile,
			       struct lp0_profile_prepared *prepared)
{
	if (profile == NULL || prepared == NULL) {
		return -EINVAL;
	}
	struct lp0_codec_profile expected;
	int32_t err = lp0_channel_plan_select(plan, station_id, &expected);
	if (err != 0) {
		return err;
	}
	if (lp0_profile_equal(&expected, profile) == false) {
		return -EACCES;
	}
	return lp0_profile_prepare(profile, prepared);
}
