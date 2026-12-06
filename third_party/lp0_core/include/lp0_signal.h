/** @file lp0_signal.h
 *
 * Origin: smartparks-opencollar-edge-fw, branch fix/existing-lp0-implementation,
 * commit 891dc4ae5ebc1a5a88701872051a4c5cbe2c447e, path app/src/lp0/lp0_signal.h.
 * Reused and published with the agreement of the rights holders (Tim van Dam, Smart Parks,
 * 2026-12-06); see LICENSING.md.
 * Changed for this repository: nothing.
 * @brief Validate and capture the LP0 signal-check setting for one visit.
 * @copyright (c) 2026 DEWESoft RealTime. All rights reserved.
 */

/**
 * @file
 * @brief Captured local LP0 signal policy
 * @defgroup lp0_signal LP0 signal checks
 * @ingroup networking
 * @{
 */
#ifndef APP_LP0_SIGNAL_H_
#define APP_LP0_SIGNAL_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Wire size of [master, CAD, RSSI enable, RSSI magnitude, margin enable, margin dB]. */
#define LP0_SIGNAL_CHECKS_SIZE 6U

/** Effective local checks, copied at visit admission and retained until the visit ends. */
struct lp0_signal_policy {
	bool cad_enabled;     /**< Effective CAD veto after applying the master switch. */
	bool rssi_enabled;    /**< Effective minimum packet RSSI gate and weak-link stop. */
	bool margin_enabled;  /**< Effective wanted-packet lead above measured background. */
	uint8_t margin_db;    /**< Inclusive required lead, from zero through 127 dB. */
	int16_t min_rssi_dbm; /**< Inclusive minimum packet RSSI, from -125 through zero dBm. */
};

/**
 * @brief Validate one complete signal-check setting without changing state.
 * @param data Borrowed six-byte setting; NULL is rejected.
 * @param length Supplied length, which must equal LP0_SIGNAL_CHECKS_SIZE.
 * @return True for Boolean switches, RSSI magnitude 0..125 and margin 0..127.
 */
bool lp0_signal_checks_valid(const uint8_t *data, size_t length);

/**
 * @brief Decode a validated setting into an immutable effective policy.
 * @param data Required array accepted by lp0_signal_checks_valid().
 * @param[out] policy Required destination; no pointers are retained.
 * @warning The master switch disables all checks without changing the stored thresholds.
 */
void lp0_signal_policy_capture(const uint8_t data[LP0_SIGNAL_CHECKS_SIZE],
			       struct lp0_signal_policy *policy);

/**
 * @brief Apply the visit's inclusive minimum packet RSSI gate.
 * @param policy Required captured visit policy.
 * @param rssi_dbm Local packet RSSI in dBm; enabled checks reject values outside -127..0.
 * @return True when disabled, or when a valid measurement reaches the minimum.
 */
bool lp0_signal_rssi_allowed(const struct lp0_signal_policy *policy, int16_t rssi_dbm);

/**
 * @brief Apply the visit's inclusive packet-to-background margin gate.
 * @param policy Required captured visit policy.
 * @param wanted_dbm Local authenticated packet RSSI in dBm.
 * @param background_dbm Strongest completed local background observation in dBm.
 * @return True when disabled, or for measurements in -127..0 separated by at least margin_db.
 * @warning Apply packet RSSI, CAD, authentication and timing checks separately.
 */
bool lp0_signal_margin_allowed(const struct lp0_signal_policy *policy, int16_t wanted_dbm,
			       int16_t background_dbm);

#ifdef __cplusplus
}
#endif

#endif /* APP_LP0_SIGNAL_H_ */
/** @} */
