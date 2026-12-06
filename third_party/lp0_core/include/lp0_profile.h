/** @file lp0_profile.h
 *
 * Origin: smartparks-opencollar-edge-fw, branch fix/existing-lp0-implementation,
 * commit 891dc4ae5ebc1a5a88701872051a4c5cbe2c447e, path app/src/lp0/lp0_profile.h.
 * Reused and published with the agreement of the rights holders (Tim van Dam, Smart Parks,
 * 2026-12-06); see LICENSING.md.
 * Changed for this repository: the Zephyr, LR11xx and firmware library includes replaced by
 * lp0_port_radio.h; nothing else.
 * @brief Validate sub-GHz offload profiles and map local IDs into a qualified channel pool.
 * @par
 * COPYRIGHT NOTICE: (c) 2026 DEWESoft RealTime. All rights reserved.
 */

/**
 * @file
 * @brief Prepare complete LoRa parameters without configuring the radio.
 * @defgroup lp0_profile LP0 radio profiles
 * @ingroup networking
 * @{
 */
#ifndef APP_LP0_PROFILE_H_
#define APP_LP0_PROFILE_H_

#include "lp0_codec.h"
#include "lp0_port_radio.h"
#include "lp0_timing.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Compiled channel qualified for the board, antenna, region and access/power policy. */
struct lp0_profile_channel {
	struct lp0_codec_profile profile; /**< Exact profile permitted on this channel. */
	uint32_t lower_hz; /**< Inclusive qualified nominal spectrum lower edge, in Hz. */
	uint32_t upper_hz; /**< Inclusive qualified nominal spectrum upper edge, in Hz. */
};

/** Complete driver parameters and airtime owned by the caller after successful validation. */
struct lp0_profile_prepared {
	struct lp0_communication_params params; /**< Explicit header, CRC and standard IQ. */
	uint32_t max_airtime_ms; /**< Airtime of a complete 255-byte frame, excluding setup margins.
				  */
};

/**
 * @brief Compare every authenticated RF field without relying on structure padding.
 * @param left Required first profile.
 * @param right Required second profile.
 * @return True for equal profiles; false for a missing pointer or different field.
 */
bool lp0_profile_equal(const struct lp0_codec_profile *left, const struct lp0_codec_profile *right);

/**
 * @brief Validate a sub-GHz PHY and prepare its complete parameters without radio side effects.
 * @param profile Required protocol profile: SF5..12, BW125/250/500, CR4/5..4/8,
 * nonzero preamble at most 65500 symbols and a board-supported requested power.
 * @param[out] prepared Required owned destination, written only on success.
 * @retval 0 The PHY fits the 150..960 MHz radio range and its maximum airtime fits the timer.
 * @retval -EINVAL An argument or PHY value is invalid.
 * @retval -ENOTSUP Frequency, power or nominal occupied spectrum is unsupported by the sub-GHz
 * path.
 * @return A negative airtime error if the maximum frame cannot be timed safely.
 * @warning This validates hardware representation only. Admission requires a qualified compiled
 * pool; antenna coverage and regional access/power qualification remain the caller's policy.
 */
int32_t lp0_profile_prepare(const struct lp0_codec_profile *profile,
			    struct lp0_profile_prepared *prepared);

/**
 * @brief Admit an exact profile from the compiled pool, including its nominal spectrum bounds.
 * @param profile Required authenticated proposed profile.
 * @param channels Borrowed qualified table, required while this call runs.
 * @param count Nonzero number of entries in channels.
 * @param[out] prepared Required destination, written only on success.
 * @retval 0 An exact qualified entry and its hardware representation were validated.
 * @retval -EACCES No exact entry permits the profile, or it crosses that entry's spectrum edges.
 * @retval -EINVAL An argument or table entry is invalid.
 * @return A negative hardware or airtime validation error.
 * @warning No radio or persistent settings are changed. Never use an unqualified table as an
 * implicit regional policy; this function does not establish channel access or ownership.
 */
int32_t lp0_profile_admit(const struct lp0_codec_profile *profile,
			  const struct lp0_profile_channel *channels, uint16_t count,
			  struct lp0_profile_prepared *prepared);

/**
 * @brief Map a local station ID and wrapped retry index into the qualified finite pool.
 * @param channels Borrowed qualified table, required during this call.
 * @param count Nonzero number of channel entries, independent of the local station count.
 * @param station_id Local protocol slot zero through 254; 255 is invalid.
 * @param retry_index Candidate offset, reduced modulo count before use.
 * @param[out] candidate Required profile copy, written only on success.
 * @param[out] next_retry_index Required wrapped offset for a later candidate, written on success.
 * @retval 0 The ID-derived candidate is valid and both outputs were written.
 * @retval -EINVAL A pointer, count or local ID is invalid.
 * @return A negative profile-admission error for an invalid table entry.
 * @warning This neither scans nor reserves a channel. A caller must bound a pass to count distinct
 * candidates, back off after exhaustion, and freeze an advertised profile for its selected visit.
 */
int32_t lp0_profile_candidate(const struct lp0_profile_channel *channels, uint16_t count,
			      uint8_t station_id, uint16_t retry_index,
			      struct lp0_codec_profile *candidate, uint16_t *next_retry_index);

#ifdef __cplusplus
}
#endif

#endif /* APP_LP0_PROFILE_H_ */
/** @} */
