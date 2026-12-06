/** @file lp0_handover.h
 *
 * Origin: smartparks-opencollar-edge-fw, branch fix/existing-lp0-implementation,
 * commit 891dc4ae5ebc1a5a88701872051a4c5cbe2c447e, path app/src/lp0/lp0_handover.h.
 * Reused and published with the agreement of the rights holders (Tim van Dam, Smart Parks,
 * 2026-12-06); see LICENSING.md.
 * Changed for this repository: the Zephyr include replaced by lp0_scan_types.h; nothing else.
 * @brief Select fixed offload channels and derive bounded PHY-aware rendezvous timing.
 * @par
 * COPYRIGHT NOTICE: (c) 2026 DEWESoft RealTime. All rights reserved.
 */

/**
 * @file
 * @brief Captured RF policy and rendezvous timing
 * @defgroup lp0_handover LP0 RF handover
 * @ingroup networking
 * @{
 */
#ifndef APP_LP0_HANDOVER_H_
#define APP_LP0_HANDOVER_H_

#include "lp0_channel_plan.h"

#include "lp0_scan_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Shared preparation allowance before complete discovery response slots, in milliseconds. */
#define LP0_HANDOVER_PREPARATION_MS  150U
/** Reply-preparation guard following channel admission, in milliseconds. */
#define LP0_SELECTION_REPLY_GUARD_MS MAX(100U, 2U * CONFIG_LP0_RX_SETUP_MARGIN_MS + 60U)
/** RX wake and late-service allowance, in milliseconds. */
#define LP0_SELECTION_RX_GUARD_MS    MAX(50U, CONFIG_LP0_RX_SETUP_MARGIN_MS + 30U)
/** Safety ceiling for selection admission, in milliseconds. */
#define LP0_SELECTION_MAX_SEARCH_MS  5000U
/** Minimum correlation peak used with the four-symbol CAD tuning. */
#define LP0_HANDOVER_CAD_DETECT_MIN  10U

/** Immutable settings-derived channel assignment and timing for one discovery attempt/session. */
struct lp0_handover_policy {
	struct lp0_channel_plan plan; /**< Fixed assignments and inherited offload PHY. */
	struct lp0_scan_config
		scan; /**< Enabled observations; zero samples and CAD checks skips scanning. */
	uint32_t selection_scan_ms; /**< Candidate observation plus setup allowance, in
				       milliseconds. */
	uint32_t scan_window_ms;    /**< Shared silent post-retune interval, in milliseconds. */
	uint32_t
		scan_fresh_ms; /**< Maximum candidate observation age at ACCEPT, in milliseconds. */
	uint32_t probe_wait_ms; /**< READY receive allowance after each PROBE, in milliseconds. */
	uint32_t link_ms; /**< Initial link-confirmation deadline after the switch, in milliseconds.
			   */
};

/**
 * @brief Capture a channel plan and derive scan and handshake bounds without radio side effects.
 * @param settings Required coherent snapshot with the requested span and offload PHY.
 * @param[out] policy Required owned destination, written only on success. Retain unchanged for
 * all operations belonging to this discovery attempt and its resulting session.
 * @retval 0 The complete channel and timing policy was prepared.
 * @retval -EINVAL A pointer or captured setting is invalid.
 * @retval -ENOTSUP The span or PHY is unsupported.
 * @retval -ERANGE A calculated observation or rendezvous exceeds a driver timing limit.
 * @return A negative channel-plan or airtime preparation error.
 * @warning Peers require matching RF settings and compiled timing policy; signal checks may differ.
 * Scan allowances and CAD
 * sensitivity still require measurement on the assembled hardware.
 */
int32_t lp0_handover_prepare(const struct lp0_settings_snapshot *settings,
			     struct lp0_handover_policy *policy);

/** Fixed ACCEPT rendezvous derived from the same SELECT TX/RX completion. */
struct lp0_selection_timing {
	int64_t reply_at_ms; /**< Station's only permitted ACCEPT transmit slot. */
	int64_t wake_at_ms;  /**< Tracker wakes early enough to configure its receiver. */
	int64_t until_ms;    /**< Exclusive completion/admission expiry, including frame airtime. */
};

/**
 * @brief Report whether a local station has one fixed offload channel to inspect.
 * @param policy Required unchanged output of successful lp0_handover_prepare().
 * @param station_id Valid local slot below station_count.
 * @param station_count Nonzero authenticated nearby count.
 * @return One for a valid assignment, or zero for an invalid assignment.
 */
uint16_t lp0_handover_candidate_count(const struct lp0_handover_policy *policy, uint8_t station_id,
				      uint8_t station_count);

/**
 * @brief Schedule one bounded ACCEPT response without extra handshake packets.
 * @param policy Required unchanged output of successful lp0_handover_prepare().
 * @param selected_at_ms Nonnegative SELECT TX/RX completion timestamp.
 * @param station_id Selected station's authenticated slot.
 * @param station_count Nonzero authenticated nearby count greater than station_id.
 * @param airtime_ms Nonzero ACCEPT airtime on the discovery PHY.
 * @param[out] timing Required destination, written only on success.
 * @retval 0 Deadlines were derived from bounded candidate and reply allowances.
 * @retval -EINVAL Invalid pointer, timestamp, airtime or station assignment.
 * @retval -ERANGE A timestamp or radio receive lifetime would overflow.
 * @warning Both peers must use matching settings and timing policy. Keep the radio lease and reject
 * late replies despite preamble RX.
 */
int32_t lp0_handover_selection_schedule(const struct lp0_handover_policy *policy,
					int64_t selected_at_ms, uint8_t station_id,
					uint8_t station_count, uint32_t airtime_ms,
					struct lp0_selection_timing *timing);
/** Delay from ACCEPT radio completion to starting retune, in milliseconds. */
#define LP0_HANDOVER_SWITCH_MS      500U
/** Separation between the shared scan cutoff and earliest first probe, in milliseconds. */
#define LP0_HANDOVER_PROBE_GUARD_MS MAX(150U, 2U * CONFIG_LP0_RX_SETUP_MARGIN_MS + 110U)

/** Immutable local deadlines anchored to the same ACCEPT transmission at both peers. */
struct lp0_handover_timing {
	int64_t switch_at_ms;  /**< ACCEPT TX/RX completion plus the authenticated switch delay. */
	int64_t scan_until_ms; /**< Latest permitted selected-channel scan completion. */
	int64_t probe_at_ms; /**< Earliest permitted handshake transmission after the quiet window.
			      */
	int64_t link_until_ms; /**< Initial link-confirmation expiry, unchanged by handshake
				* retries.
				*/
};

/**
 * @brief Derive the shared quiet window and rendezvous deadlines from ACCEPT completion.
 * @param policy Required unchanged output of successful lp0_handover_prepare().
 * @param accepted_at_ms Nonnegative local radio completion timestamp for ACCEPT TX or RX.
 * @param switch_delay_ms Authenticated retune delay, from one through 60000 milliseconds.
 * @param[out] timing Required owned destination, written only on success.
 * @retval 0 All absolute deadlines were prepared without radio side effects.
 * @retval -EINVAL A pointer, timestamp or authenticated delay is invalid.
 * @retval -ERANGE Adding the bounded rendezvous lifetime would overflow the timestamp.
 * @warning Both peers require matching settings and timing policy. Neither may transmit handshake
 * traffic before probe_at_ms or admit a selected-channel scan past scan_until_ms. This does not
 * establish channel ownership or a bound on physical interrupt timestamp skew.
 */
int32_t lp0_handover_schedule(const struct lp0_handover_policy *policy, int64_t accepted_at_ms,
			      uint16_t switch_delay_ms, struct lp0_handover_timing *timing);

/**
 * @brief Look up the tuned four-symbol LR11xx CAD peak ratio for a LoRa PHY.
 * @param spreading_factor SF5 through SF12.
 * @param bandwidth Wire bandwidth index: zero, one or two for 125, 250 or 500 kHz.
 * @param[out] peak Required destination for the detect_peak ratio, written only on success.
 * @retval 0 A tuned value exists; use it with LP0_HANDOVER_CAD_DETECT_MIN.
 * @retval -ENOTSUP The PHY has no tuning entry, or peak is NULL.
 */
int32_t lp0_handover_cad_peak(uint8_t spreading_factor, uint8_t bandwidth, uint8_t *peak);

/**
 * @brief Get the shared preparation prefix for the compiled policy.
 * @return Milliseconds reserved for focus admission and reply setup in every build.
 */
uint32_t lp0_handover_preparation_ms(void);

/**
 * @brief Select the fixed channel at station_id modulo the prepared channel count.
 * @param policy Required unchanged output of successful lp0_handover_prepare().
 * @param station_id Local response slot zero through 254.
 * @param station_count Nonzero nearby count greater than station_id.
 * @param retry_index Unused search offset; every attempt selects the same assigned channel.
 * @param[out] profile Required caller-owned destination, written only on success.
 * @param[out] next_retry_index Required caller-owned destination, set to zero only on success.
 * @retval 0 The assigned profile was copied.
 * @retval -EINVAL The local assignment or an output pointer is invalid.
 * @return Other negative values indicate profile validation failure; outputs remain unchanged.
 * @warning A busy assigned channel defers to fresh discovery; retries never select an alternative.
 * Assignments share a channel when the nearby count exceeds the filtered channel count. Retain
 * the prepared policy for the visit. Selection alone establishes no channel ownership.
 */
int32_t lp0_handover_candidate(const struct lp0_handover_policy *policy, uint8_t station_id,
			       uint8_t station_count, uint16_t retry_index,
			       struct lp0_codec_profile *profile, uint16_t *next_retry_index);

/**
 * @brief Admit only the selected station's exact fixed profile and prepare its complete PHY.
 * @param policy Required unchanged output of successful lp0_handover_prepare().
 * @param station_id Selected station's authenticated slot below the captured station count.
 * @param profile Required authenticated proposed profile.
 * @param[out] prepared Required owned destination, written only on success.
 * @retval 0 The profile matches the station assignment and hardware representation.
 * @retval -EINVAL A pointer or station assignment is invalid.
 * @retval -EACCES The profile differs from the station's assignment.
 * @return A negative profile validation error.
 * @warning Admission does not establish antenna performance or channel ownership.
 */
int32_t lp0_handover_admit(const struct lp0_handover_policy *policy, uint8_t station_id,
			   const struct lp0_codec_profile *profile,
			   struct lp0_profile_prepared *prepared);

/**
 * @brief Copy the settings-derived background measurement and optional CAD policy.
 * @param policy Required unchanged output of successful lp0_handover_prepare().
 * @param[out] config Required caller-owned destination; no pointer is retained.
 * @warning Skip the scanner when both observation counts are zero. Otherwise collect RSSI only
 * for the margin check, and CAD only when enabled. A CAD detection vetoes admission.
 */
void lp0_handover_scan_config(const struct lp0_handover_policy *policy,
			      struct lp0_scan_config *config);

/**
 * @brief Validate complete, timely requested RSSI/CAD observations without LoRa activity.
 * @param operation Borrowed terminal scan metadata; NULL is rejected.
 * @param result Terminal radio result; only zero is eligible.
 * @param frequency_hz Required candidate or selected sub-GHz frequency, in Hz.
 * @return True for complete requested observations at the expected frequency with no CAD detection.
 * A zero-observation operation is rejected; disabled scanning must bypass the scanner entirely.
 * @warning Caller must match the current operation ID and generation first. This checks scan
 * evidence only; combine it with the wanted-packet margin and the absolute signal threshold.
 */
bool lp0_handover_scan_usable(const struct lp0_operation_info *operation, int32_t result,
			      uint32_t frequency_hz);

#ifdef __cplusplus
}
#endif
#endif /* APP_LP0_HANDOVER_H_ */
/** @} */
