/** @file lp0_timing.h
 *
 * Origin: smartparks-opencollar-edge-fw, branch fix/existing-lp0-implementation,
 * commit 891dc4ae5ebc1a5a88701872051a4c5cbe2c447e, path lib/lp0_communication/lp0_timing.h.
 * Reused and published with the agreement of the rights holders (Tim van Dam, Smart Parks,
 * 2026-12-06); see LICENSING.md.
 * Changed for this repository: nothing.
 *
 * @brief Timing limits and APIs for LP0 airtime and station discovery response slots.
 *
 * @par
 * COPYRIGHT NOTICE: (c) 2026 Irnas. All rights reserved.
 */

/**
 * @defgroup lp0_timing LP0 timing
 * @ingroup lp0_communication
 * @{
 */
#ifndef LP0_TIMING_H
#define LP0_TIMING_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct lp0_communication_params;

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
		   uint32_t *airtime_ms);

#define LP0_RX_CONTINUOUS        0xFFFFFFU
#define LP0_RADIO_MAX_TIMEOUT_MS 511999U

/** CAD symbols per station listening check, matching the tuned four-symbol thresholds. */
#define LP0_CAD_LISTEN_SYMBOLS 4U
/** Wake-preamble symbols left after a detection for the receiver to lock. */
#define LP0_CAD_LOCK_SYMBOLS   8U

/** LR11xx duty-cycle timings for station CAD listening, in 32.768 kHz radio timer steps. */
struct lp0_cad_timing {
	uint32_t cad_steps;   /**< Activity window for one CAD check, with two spare symbols. */
	uint32_t sleep_steps; /**< Radio sleep between checks, CONFIG_LP0_CAD_SLEEP_MS. */
	uint32_t rx_timeout_steps; /**< RX after a detection: one wake preamble plus margin. */
};

/**
 * @brief Calculate the LoRa preamble that keeps a frame on air across one station CAD sleep.
 *
 * @param[in] params Standard-LoRa PHY; only spreading factor and bandwidth are read.
 * @param[out] symbols Wake preamble length in symbols; written only on success.
 *
 * Every frame meant for a listening station uses this preamble: sleep period, wake guard, one
 * CAD check and a lock allowance, rounded up to whole symbols. Senders and stations derive it from
 * the same PHY and build-time constants, so no setting has to match across devices.
 *
 * @retval 0 The preamble length was calculated.
 * @retval -EINVAL A pointer, spreading factor or bandwidth is invalid.
 * @retval -ERANGE The preamble exceeds the 65500-symbol radio limit.
 */
int32_t lp0_wake_preamble_symbols(const struct lp0_communication_params *params, uint16_t *symbols);

/**
 * @brief Calculate the LR11xx duty-cycle timings for station CAD listening.
 *
 * @param[in] params Standard-LoRa PHY; only spreading factor and bandwidth are read.
 * @param[out] timing Duty-cycle and post-detection timings; written only on success.
 *
 * @retval 0 The timings were calculated and fit the radio's 24-bit timer fields.
 * @retval -EINVAL A pointer, spreading factor or bandwidth is invalid.
 * @retval -ERANGE The wake preamble or a timing exceeds its radio limit.
 */
int32_t lp0_cad_listen_timing(const struct lp0_communication_params *params,
			      struct lp0_cad_timing *timing);

/**
 * @brief Calculate a station's ACK response offset within the custom listening interval.
 *
 * @param[in] interval_ms Complete custom listening interval in milliseconds; must be nonzero.
 * @param[in] station_id Zero-based station slot index.
 * @param[in] station_count Number of slots; zero selects a single slot.
 * @param[in] airtime_ms Nonzero complete ACK airtime in milliseconds, at most the radio limit.
 * @param[out] delay_ms Offset from RX_DONE in milliseconds; written only on success.
 *
 * @warning Slots use integer division of interval_ms; any remainder is unused. The returned offset
 * is relative to RX_DONE, so callers must account for time already spent processing RX.
 *
 * @retval 0 The ACK and setup guards fit within the station's slot.
 * @retval -EINVAL The output pointer is NULL, the interval is zero, airtime is invalid or the
 * station index is invalid.
 * @retval -ERANGE ACK airtime plus both setup guards exceeds the slot width.
 */
int lp0_slot_delay_ms(uint32_t interval_ms, uint8_t station_id, uint8_t station_count,
		      uint32_t airtime_ms, uint32_t *delay_ms);

/**
 * @brief Budget a preparation prefix and every complete discovery OFFER without shrinking slots.
 * @param minimum_ms Configured minimum total RX duration, in milliseconds; zero is permitted.
 * @param station_count Number of local response slots; zero selects one slot.
 * @param airtime_ms Nonzero complete OFFER airtime, at most the radio timeout limit.
 * @param preparation_ms Shared time before the first slot, including bounded scanning and return
 * to discovery; zero preserves the existing discovery schedule.
 * @param[out] interval_ms Required total RX duration, written only on success.
 * @retval 0 The minimum or complete preparation-and-slots budget was selected.
 * @retval -EINVAL A pointer or airtime value is invalid.
 * @retval -ERANGE The total duration cannot fit uint32_t milliseconds.
 * @warning Both peers must use the same preparation allowance. This does not enable scanning or
 * extend a live interval; select the budget before sending DISCOVER.
 */
int32_t lp0_discovery_interval_ms(uint32_t minimum_ms, uint8_t station_count, uint32_t airtime_ms,
				  uint32_t preparation_ms, uint32_t *interval_ms);

/**
 * @brief Locate a complete OFFER slot after the shared discovery preparation prefix.
 * @param interval_ms Total agreed RX interval, including the preparation prefix.
 * @param station_id Local slot zero through station_count minus one.
 * @param station_count Number of slots; zero selects one slot.
 * @param airtime_ms Nonzero complete OFFER airtime, at most the radio timeout limit.
 * @param preparation_ms Shared preparation duration, strictly less than interval_ms.
 * @param[out] delay_ms Required offset from DISCOVER completion, written only on success.
 * @retval 0 The station's OFFER and guards fit after preparation.
 * @retval -EINVAL A pointer, interval, station index or airtime is invalid.
 * @retval -ERANGE The prefix or OFFER and guards cannot fit.
 * @warning Slots use integer division of the duration remaining after preparation. Account for
 * processing and scanning already elapsed before transmitting at the returned absolute offset.
 */
int32_t lp0_slot_delay_with_preparation_ms(uint32_t interval_ms, uint8_t station_id,
					   uint8_t station_count, uint32_t airtime_ms,
					   uint32_t preparation_ms, uint32_t *delay_ms);

/**
 * @brief Derive an absolute randomized retry deadline without counting elapsed RX twice.
 * @param ping_done_ms Own PING TX completion uptime in milliseconds, nonnegative.
 * @param reservation_ms Captured full OFFER window plus SELECT airtime and guards.
 * @param cleanup_done_ms Actual cleanup completion uptime, nonnegative.
 * @param minimum_retry_ms Guard after cleanup, in milliseconds.
 * @param failures Consecutive failures; zero/one use one reservation of jitter, capped at eight.
 * @param random Fresh independent random uint32_t value.
 * @return Absolute uptime: max(PING completion plus reservation, cleanup plus guard) plus jitter.
 * Jitter is inclusive zero through max(reservation, guard) times 2^min(failures-1, 3), capped
 * at UINT32_MAX minus one milliseconds. Timing inputs must fit signed 64-bit addition.
 */
int64_t lp0_discovery_retry_at_ms(int64_t ping_done_ms, uint32_t reservation_ms,
				  int64_t cleanup_done_ms, uint32_t minimum_retry_ms,
				  uint8_t failures, uint32_t random);

#ifdef __cplusplus
}
#endif

#endif /* LP0_TIMING_H */
/** @} */
