/** @file lp0_handover.c
 *
 * Origin: smartparks-opencollar-edge-fw, branch fix/existing-lp0-implementation,
 * commit 891dc4ae5ebc1a5a88701872051a4c5cbe2c447e, path app/src/lp0/lp0_handover.c.
 * Reused and published with the agreement of the rights holders (Tim van Dam, Smart Parks,
 * 2026-12-06); see LICENSING.md.
 * Changed for this repository: the Zephyr include removed; nothing else.
 * @brief Derive fixed channel admission and rendezvous timing from captured PHY settings.
 * @copyright (c) 2026 DEWESoft RealTime. All rights reserved.
 */

#include "lp0_handover.h"

#include <errno.h>

int32_t lp0_handover_cad_peak(uint8_t spreading_factor, uint8_t bandwidth, uint8_t *peak)
{
	if (peak == NULL || bandwidth > 2U || spreading_factor < 5U || spreading_factor > 12U) {
		return -ENOTSUP;
	}
	/* Retain the pinned smtc_d2d.c four-symbol tuning for SF7-SF12. */
	static const uint8_t peaks[][6] = {
		{57U, 63U, 63U, 67U, 71U, 73U},
		{82U, 90U, 83U, 85U, 84U, 87U},
	};
	/* Semtech SWSD003 lr11xx/apps/cad/main_cad.c, four symbols, DetMin=10.
	 * Its SF5/6 rows distinguish BW125, BW250 and BW500. See README for provenance.
	 */
	static const uint8_t fast_peaks[][2] = {{44U, 46U}, {45U, 47U}, {58U, 66U}};
	*peak = spreading_factor < 7U ? fast_peaks[bandwidth][spreading_factor - 5U]
				      : peaks[bandwidth == 2U][spreading_factor - 7U];
	return 0;
}

/**
 * @brief Prepare enabled observations and a common CAD-capable timing allowance.
 * @param profile Required hardware-validated profile with wire bandwidth zero through two.
 * @param signal Required captured local check policy.
 * @param[out] scan Required owned destination, written only on success.
 * @param[out] timing_ms Required common allowance, independent of local enabled checks.
 * @retval 0 Scan parameters and their complete lifetime were prepared; zero timeout skips scanning.
 * @retval -ENOTSUP The spreading factor has no CAD tuning entry.
 * @retval -ERANGE The observation lifetime exceeds the driver's scan limit.
 */
static int32_t prv_scan_prepare(const struct lp0_codec_profile *profile,
				const struct lp0_signal_policy *signal,
				struct lp0_scan_config *scan, uint32_t *timing_ms)
{
	struct lp0_scan_config result = {.settling_ms = 30U,
					 .interval_ms = 5U,
					 .sample_count = 4U,
					 .busy_rssi_dbm = 0,
					 .collect_all = true,
					 .timeout_ms = 100U};
	uint8_t peak;
	int32_t err = lp0_handover_cad_peak(profile->spreading_factor, profile->bandwidth, &peak);
	if (err != 0) {
		return err;
	}
	result.cad = (struct lp0_scan_cad_config){.checks = 3U,
						  .symbols = 4U,
						  .detect_peak = peak,
						  .detect_min = LP0_HANDOVER_CAD_DETECT_MIN,
						  .interval_ms = 5U,
						  .stop_on_detection = true};
	uint32_t bandwidth_hz = 125000U << profile->bandwidth;
	/* Budget two extra symbols per CAD and 100 ms for RSSI, setup and service.
	 * This is a scheduling allowance, not a measured CAD completion time.
	 */
	uint32_t cad_numerator =
		(result.cad.symbols + 2U) * (1U << profile->spreading_factor) * 1000U;
	uint32_t cad_ms = (cad_numerator + bandwidth_hz - 1U) / bandwidth_hz;
	uint32_t timeout_ms =
		MAX(150U, 100U + result.cad.checks * (cad_ms + result.cad.interval_ms));
	if (timeout_ms > LP0_SCAN_MAX_TIMEOUT_MS) {
		return -ERANGE;
	}
	result.timeout_ms = timeout_ms;
	*timing_ms = result.timeout_ms;
	if (signal->cad_enabled == false) {
		result.cad.checks = 0U;
		result.timeout_ms = 100U;
	}
	if (signal->margin_enabled == false) {
		result.sample_count = 0U;
		result.settling_ms = 0U;
		result.interval_ms = 0U;
		if (signal->cad_enabled == false) {
			result.timeout_ms = 0U;
		}
	}
	*scan = result;
	return 0;
}

int32_t lp0_handover_prepare(const struct lp0_settings_snapshot *settings,
			     struct lp0_handover_policy *policy)
{
	if (settings == NULL || policy == NULL) {
		return -EINVAL;
	}
	struct lp0_handover_policy result = {0};
	int32_t err = lp0_channel_plan_prepare(settings, &result.plan);
	if (err != 0) {
		return err;
	}
	struct lp0_profile_prepared prepared;
	err = lp0_profile_prepare(&result.plan.profile, &prepared);
	if (err != 0) {
		return err;
	}
	uint32_t common_scan_ms;
	err = prv_scan_prepare(&result.plan.profile, &settings->signal, &result.scan,
			       &common_scan_ms);
	if (err != 0) {
		return err;
	}
	uint32_t control_ms;
	err = lp0_airtime_ms(&prepared.params, false, 35U, &control_ms);
	if (err != 0) {
		return err;
	}
	result.selection_scan_ms = MAX(200U, common_scan_ms + CONFIG_LP0_RX_SETUP_MARGIN_MS + 30U);
	result.scan_window_ms = MAX(750U, common_scan_ms + CONFIG_LP0_RX_SETUP_MARGIN_MS + 80U);
	result.scan_fresh_ms = MAX(750U, result.selection_scan_ms + LP0_SELECTION_REPLY_GUARD_MS);
	uint32_t turn_margin_ms = 2U * CONFIG_LP0_RX_SETUP_MARGIN_MS + 60U;
	uint64_t probe_wait_ms = MAX(UINT64_C(750), 2U * (uint64_t)control_ms + turn_margin_ms);
	/* Reserve three complete attempts and one maximum DATA frame after READY.
	 * Retries consume this fixed allowance and cannot move its deadline.
	 */
	uint64_t link_ms = MAX(UINT64_C(5000), result.scan_window_ms + LP0_HANDOVER_PROBE_GUARD_MS +
						       3U * ((uint64_t)control_ms + probe_wait_ms +
							     turn_margin_ms) +
						       prepared.max_airtime_ms + 1000U);
	if (probe_wait_ms > LP0_RADIO_MAX_TIMEOUT_MS || link_ms > LP0_RADIO_MAX_TIMEOUT_MS) {
		return -ERANGE;
	}
	result.probe_wait_ms = probe_wait_ms;
	result.link_ms = link_ms;
	*policy = result;
	return 0;
}

int32_t lp0_handover_schedule(const struct lp0_handover_policy *policy, int64_t accepted_at_ms,
			      uint16_t switch_delay_ms, struct lp0_handover_timing *timing)
{
	if (policy == NULL || timing == NULL || accepted_at_ms < 0 || switch_delay_ms == 0U ||
	    switch_delay_ms > 60000U || policy->scan_window_ms == 0U ||
	    policy->link_ms <= (uint64_t)policy->scan_window_ms + LP0_HANDOVER_PROBE_GUARD_MS) {
		return -EINVAL;
	}
	uint64_t lifetime = (uint64_t)switch_delay_ms + policy->link_ms;
	if (policy->link_ms > LP0_RADIO_MAX_TIMEOUT_MS ||
	    accepted_at_ms > INT64_MAX - (int64_t)lifetime) {
		return -ERANGE;
	}
	struct lp0_handover_timing result = {
		.switch_at_ms = accepted_at_ms + switch_delay_ms,
		.scan_until_ms = accepted_at_ms + switch_delay_ms + policy->scan_window_ms,
		.probe_at_ms = accepted_at_ms + switch_delay_ms + policy->scan_window_ms +
			       LP0_HANDOVER_PROBE_GUARD_MS,
		.link_until_ms = accepted_at_ms + (int64_t)lifetime,
	};
	*timing = result;
	return 0;
}

uint32_t lp0_handover_preparation_ms(void)
{
	return LP0_HANDOVER_PREPARATION_MS;
}

uint16_t lp0_handover_candidate_count(const struct lp0_handover_policy *policy, uint8_t station_id,
				      uint8_t station_count)
{
	if (policy == NULL || policy->plan.channel_count == 0U || station_count == 0U ||
	    station_count != policy->plan.station_count || station_id >= station_count) {
		return 0U;
	}
	return 1U;
}

int32_t lp0_handover_selection_schedule(const struct lp0_handover_policy *policy,
					int64_t selected_at_ms, uint8_t station_id,
					uint8_t station_count, uint32_t airtime_ms,
					struct lp0_selection_timing *timing)
{
	if (timing == NULL || selected_at_ms < 0 || station_count == 0U ||
	    station_id >= station_count || airtime_ms == 0U) {
		return -EINVAL;
	}
	uint32_t delay = LP0_SELECTION_REPLY_GUARD_MS;
	if (lp0_handover_candidate_count(policy, station_id, station_count) == 0U ||
	    policy->selection_scan_ms == 0U) {
		return -EINVAL;
	}
	if (policy->selection_scan_ms > LP0_SELECTION_MAX_SEARCH_MS - delay) {
		return -ERANGE;
	}
	delay += policy->selection_scan_ms;
	uint64_t lifetime = (uint64_t)delay + airtime_ms + 2U * LP0_SELECTION_RX_GUARD_MS;
	if (lifetime > LP0_RADIO_MAX_TIMEOUT_MS || selected_at_ms > INT64_MAX - (int64_t)lifetime) {
		return -ERANGE;
	}
	*timing = (struct lp0_selection_timing){
		.reply_at_ms = selected_at_ms + delay,
		.wake_at_ms = selected_at_ms + delay - LP0_SELECTION_RX_GUARD_MS,
		.until_ms = selected_at_ms + (int64_t)lifetime,
	};
	return 0;
}

int32_t lp0_handover_candidate(const struct lp0_handover_policy *policy, uint8_t station_id,
			       uint8_t station_count, uint16_t retry_index,
			       struct lp0_codec_profile *profile, uint16_t *next_retry_index)
{
	if (lp0_handover_candidate_count(policy, station_id, station_count) == 0U ||
	    profile == NULL || next_retry_index == NULL) {
		return -EINVAL;
	}
	(void)retry_index;
	int32_t err = lp0_channel_plan_select(&policy->plan, station_id, profile);
	if (err == 0) {
		*next_retry_index = 0U;
	}
	return err;
}

int32_t lp0_handover_admit(const struct lp0_handover_policy *policy, uint8_t station_id,
			   const struct lp0_codec_profile *profile,
			   struct lp0_profile_prepared *prepared)
{
	if (policy == NULL) {
		return -EINVAL;
	}
	return lp0_channel_plan_admit(&policy->plan, station_id, profile, prepared);
}

void lp0_handover_scan_config(const struct lp0_handover_policy *policy,
			      struct lp0_scan_config *config)
{
	*config = policy->scan;
}

bool lp0_handover_scan_usable(const struct lp0_operation_info *operation, int32_t result,
			      uint32_t frequency_hz)
{
	if (operation == NULL || result != 0 || operation->kind != LP0_OPERATION_SCAN ||
	    operation->terminal == false || operation->frequency_hz != frequency_hz ||
	    frequency_hz < 150000000U || frequency_hz > 960000000U) {
		return false;
	}
	const struct lp0_scan_config *config = &operation->scan_config;
	const struct lp0_scan_result *scan = &operation->scan;
	bool rssi_valid = config->sample_count == 0U ||
			  (scan->peak_rssi_dbm >= -127 && scan->peak_rssi_dbm <= 0 &&
			   scan->last_sample_at_ms > 0 &&
			   scan->last_sample_at_ms >= operation->started_at_ms &&
			   scan->last_sample_at_ms <= operation->completed_at_ms);
	bool cad_valid =
		config->cad.checks == 0U ||
		(scan->last_cad_at_ms > 0 && scan->last_cad_at_ms >= operation->started_at_ms &&
		 scan->last_cad_at_ms <= operation->completed_at_ms);
	return config->collect_all == true &&
	       (config->sample_count > 0U || config->cad.checks > 0U) &&
	       config->sample_count <= LP0_SCAN_MAX_SAMPLES &&
	       scan->samples == config->sample_count &&
	       config->cad.checks <= LP0_SCAN_MAX_CAD_CHECKS &&
	       scan->cad_checks == config->cad.checks && scan->cad_detected == 0U &&
	       rssi_valid == true && cad_valid == true &&
	       operation->completed_at_ms >= operation->started_at_ms &&
	       operation->completed_at_ms < operation->deadline_ms;
}
