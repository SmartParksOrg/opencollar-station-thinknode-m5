/** @file lp0_signal.c
 *
 * Origin: smartparks-opencollar-edge-fw, branch fix/existing-lp0-implementation,
 * commit 891dc4ae5ebc1a5a88701872051a4c5cbe2c447e, path app/src/lp0/lp0_signal.c.
 * Reused and published with the agreement of the rights holders (Tim van Dam, Smart Parks,
 * 2026-12-06); see LICENSING.md.
 * Changed for this repository: nothing.
 * @brief Decode independent LP0 signal gates from their common persistent setting.
 * @copyright (c) 2026 DEWESoft RealTime. All rights reserved.
 */
#include "lp0_signal.h"

#include <string.h>

bool lp0_signal_checks_valid(const uint8_t *data, size_t length)
{
	/* data[0]: Master enable for all signal checks (0/1).
	 * data[1]: CAD check enable (0/1).
	 * data[2]: Minimum packet RSSI check and weak-link stop enable (0/1).
	 * data[3]: RSSI magnitude (0..125), negated to obtain the minimum in dBm.
	 * data[4]: Packet-to-background margin check enable (0/1).
	 * data[5]: Minimum packet-to-background margin in dB (0..127).
	 */
	return data != NULL && length == LP0_SIGNAL_CHECKS_SIZE && data[0] <= 1U && data[1] <= 1U &&
	       data[2] <= 1U && data[3] <= 125U && data[4] <= 1U && data[5] <= 127U;
}

void lp0_signal_policy_capture(const uint8_t data[LP0_SIGNAL_CHECKS_SIZE],
			       struct lp0_signal_policy *policy)
{
	memset(policy, 0, sizeof(*policy));
	policy->cad_enabled = data[0] == 1U && data[1] == 1U;
	policy->rssi_enabled = data[0] == 1U && data[2] == 1U;
	policy->margin_enabled = data[0] == 1U && data[4] == 1U;
	policy->min_rssi_dbm = -(int16_t)data[3];
	policy->margin_db = data[5];
}

bool lp0_signal_rssi_allowed(const struct lp0_signal_policy *policy, int16_t rssi_dbm)
{
	return policy->rssi_enabled == false ||
	       (rssi_dbm >= -127 && rssi_dbm <= 0 && rssi_dbm >= policy->min_rssi_dbm);
}

bool lp0_signal_margin_allowed(const struct lp0_signal_policy *policy, int16_t wanted_dbm,
			       int16_t background_dbm)
{
	return policy->margin_enabled == false ||
	       (wanted_dbm >= -127 && wanted_dbm <= 0 && background_dbm >= -127 &&
		background_dbm <= 0 && (int32_t)wanted_dbm - background_dbm >= policy->margin_db);
}
