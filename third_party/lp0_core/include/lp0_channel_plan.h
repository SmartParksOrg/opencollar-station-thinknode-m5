/** @file lp0_channel_plan.h
 *
 * Origin: smartparks-opencollar-edge-fw, branch fix/existing-lp0-implementation,
 * commit 891dc4ae5ebc1a5a88701872051a4c5cbe2c447e, path app/src/lp0/lp0_channel_plan.h.
 * Reused and published with the agreement of the rights holders (Tim van Dam, Smart Parks,
 * 2026-12-06); see LICENSING.md.
 * Changed for this repository: the include of lp0_settings.h removed; the settings
 * snapshot comes from lp0_port_radio.h through lp0_profile.h. Nothing else.
 *
 * @brief Build fixed LP0 channel assignments from captured network and PHY settings.
 *
 * @par
 * COPYRIGHT NOTICE: (c) 2026 DEWESoft RealTime. All rights reserved.
 */

/**
 * @file
 * @brief Keep offload assignments inside a finite frequency span and clear of discovery.
 * @defgroup lp0_channel_plan LP0 channel plans
 * @ingroup networking
 * @{
 */

#ifndef APP_LP0_CHANNEL_PLAN_H_
#define APP_LP0_CHANNEL_PLAN_H_

#include "lp0_profile.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Own a prepared frequency grid and its filtered channel count.
 *
 * Read fields for diagnostics only. Keep the complete value unchanged after successful preparation
 * and retain it while selecting or admitting profiles. No settings pointers are retained.
 */
struct lp0_channel_plan {
	struct lp0_codec_profile
		profile;          /**< Common PHY; frequency is the first unfiltered center. */
	uint32_t lower_hz;        /**< Inclusive lower nominal spectrum edge, in Hz. */
	uint32_t upper_hz;        /**< Inclusive upper nominal spectrum edge, in Hz. */
	uint32_t spacing_hz;      /**< Center separation, rounded strictly up to 1 kHz. */
	uint32_t first_hz;        /**< First unfiltered center on the 1 kHz grid. */
	uint32_t discovery_tx_hz; /**< Discovery TX center excluded with the same spacing. */
	uint32_t discovery_rx_hz; /**< Discovery RX center excluded with the same spacing. */
	uint16_t channel_count;   /**< Nonzero count after both discovery exclusions. */
	uint16_t grid_count;      /**< Nonzero count before discovery exclusions. */
	uint8_t station_count;    /**< Local slot count, with configured zero normalized to one. */
};

/**
 * @brief Prepare a finite channel plan without changing radio or persistent state.
 * @param settings Required coherent snapshot. node[3] selects full 863-923 MHz mode with zero or
 * the lr_region span with one. radio supplies SF5..12, raw LR11xx BW125/250/500 and CR4/5..4/8.
 * @param[out] plan Required owned destination, written only on success and separate from settings.
 * @retval 0 The grid, PHY and nonempty filtered channel count are valid.
 * @retval -EINVAL A pointer, selector, spreading factor or coding rate is invalid.
 * @retval -ENOTSUP The bandwidth, regional span, requested power or radio representation is
 * unsupported.
 * @retval -ENOSPC No complete channel remains inside the span after discovery exclusions.
 * @retval -ERANGE A computed spacing, count or airtime cannot be represented.
 * @return A negative profile-preparation error.
 * @warning The guard is engineering policy, not proof of RF isolation or exclusive ownership.
 * No hardware operations, allocation or settings publication occur.
 */
int32_t lp0_channel_plan_prepare(const struct lp0_settings_snapshot *settings,
				 struct lp0_channel_plan *plan);

/**
 * @brief Select one fixed channel by local station ID modulo the filtered channel count.
 * @param plan Required unchanged output of successful lp0_channel_plan_prepare().
 * @param station_id Local slot below plan->station_count; 255 is forbidden.
 * @param[out] profile Required destination separate from plan, written only on success.
 * @retval 0 The station's complete profile was selected and validated.
 * @retval -EINVAL A pointer, local slot or plan shape is invalid.
 * @return A negative profile-preparation error.
 * @warning Selection performs no channel scan or reservation and changes no hardware state.
 */
int32_t lp0_channel_plan_select(const struct lp0_channel_plan *plan, uint8_t station_id,
				struct lp0_codec_profile *profile);

/**
 * @brief Admit only the exact PHY and fixed frequency assigned to the selected station.
 * @param plan Required unchanged output of successful lp0_channel_plan_prepare().
 * @param station_id Local slot below plan->station_count; 255 is forbidden.
 * @param profile Required received profile, borrowed for this call.
 * @param[out] prepared Required owned destination separate from inputs, written only on success.
 * @retval 0 The profile matches and its radio parameters and airtime were prepared.
 * @retval -EINVAL A pointer, local slot or plan shape is invalid.
 * @retval -EACCES A profile field differs from the station's fixed assignment.
 * @return A negative profile-preparation error.
 * @warning No hardware, settings or plan state is changed.
 */
int32_t lp0_channel_plan_admit(const struct lp0_channel_plan *plan, uint8_t station_id,
			       const struct lp0_codec_profile *profile,
			       struct lp0_profile_prepared *prepared);

#ifdef __cplusplus
}
#endif

#endif /* APP_LP0_CHANNEL_PLAN_H_ */

/**
 * @}
 */
