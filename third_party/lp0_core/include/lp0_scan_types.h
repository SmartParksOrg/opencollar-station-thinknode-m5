/** @file lp0_scan_types.h
 *
 * @brief Operation and channel-scan types of the LP0 radio layer.
 *
 * Origin: smartparks-opencollar-edge-fw, branch fix/existing-lp0-implementation,
 * commit 891dc4ae5ebc1a5a88701872051a4c5cbe2c447e, path
 * lib/lp0_communication/lp0_communication.h, lines 76 to 102 and 116 to 161.
 * Reused and published with the agreement of the rights holders (Tim van Dam, Smart Parks,
 * 2026-12-06); see LICENSING.md.
 * Changed for this repository: only these type definitions are taken; the rest of that
 * header belongs to the firmware's LR11xx radio layer, which a station does not have.
 *
 * @par
 * COPYRIGHT NOTICE: (c) 2025 Irnas.  All rights reserved.
 */
#ifndef LP0_SCAN_TYPES_H
#define LP0_SCAN_TYPES_H

#include "lp0_port_radio.h"

#ifdef __cplusplus
extern "C" {
#endif

enum lp0_operation_kind {
	LP0_OPERATION_TX,
	LP0_OPERATION_RX,
	LP0_OPERATION_SCAN /**< Bounded RSSI and/or CAD observations without frame delivery.
			    */
};

/** Maximum number of RSSI observations in one owned scan. */
#define LP0_SCAN_MAX_SAMPLES    32U
/** Maximum scan lifetime, including radio setup, in milliseconds. */
#define LP0_SCAN_MAX_TIMEOUT_MS 1000U
/** Maximum number of optional LoRa CAD comparisons in one owned scan. */
#define LP0_SCAN_MAX_CAD_CHECKS 8U

/** Optional LoRa CAD observations; zero checks disables CAD.
 * CAD uses the staged frequency, SF and BW, then returns to standby RC without RX or TX.
 * Detection sensitivity must be qualified for that PHY. CAD cannot rule out other modulations
 * or hidden transmitters, and these observations do not override the RSSI busy result.
 */
struct lp0_scan_cad_config {
	uint8_t checks;       /**< Zero disables CAD; otherwise at most LP0_SCAN_MAX_CAD_CHECKS. */
	uint8_t symbols;      /**< Actual symbol count: 1, 2, 4, 8 or 16, not an encoded index. */
	uint8_t detect_peak;  /**< LR11xx correlator peak ratio in eighths, from 1 through 255. */
	uint8_t detect_min;   /**< LR11xx minimum correlation peak ratio, from 0 through 181. */
	uint16_t interval_ms; /**< Nonzero minimum spacing after each completed CAD check. */
	bool stop_on_detection; /**< Complete immediately when CAD detects activity. */
};

/** Copied scan policy. A scan never changes channels or reserves spectrum for its caller. */
struct lp0_scan_config {
	uint16_t settling_ms;  /**< At least 30 ms after RX starts; ignored without RSSI samples. */
	uint16_t interval_ms;  /**< Nonzero RSSI sample spacing in ms; ignored without samples. */
	uint8_t sample_count;  /**< Zero through LP0_SCAN_MAX_SAMPLES; zero requires CAD checks. */
	int16_t busy_rssi_dbm; /**< Inclusive busy threshold, from -127 through zero dBm. */
	uint16_t timeout_ms; /**< Absolute lifetime from admission, at most LP0_SCAN_MAX_TIMEOUT_MS.
			      */
	bool collect_all;    /**< Collect every RSSI sample despite busy detection; zero preserves
				early exit. */
	/** Optional comparison after RSSI samples, or immediately when sample_count is zero. */
	struct lp0_scan_cad_config cad;
};

/** Observations belonging to the captured scan operation, also available on failure. */
struct lp0_scan_result {
	int16_t peak_rssi_dbm; /**< Strongest observation; INT16_MIN when samples is zero. */
	uint8_t samples; /**< Observations completed before success, busy detection or failure. */
	bool busy;       /**< At least one observation reached the captured inclusive threshold. */
	int64_t last_sample_at_ms; /**< Uptime of the last observation; zero without observations.
				    */
	uint8_t cad_checks;     /**< CAD_DONE observations completed before success or failure. */
	uint8_t cad_detected;   /**< Completed CAD checks that also reported CAD_DETECTED. */
	int64_t last_cad_at_ms; /**< Last CAD_DONE uptime, or zero without completed checks. */
};

/** Immutable operation identity/configuration, copied into completion notifications. */
struct lp0_operation_info {
	uint32_t id;
	enum lp0_operation_kind kind;
	uint32_t tag; /* Caller-owned purpose, captured at start. */
	uint32_t frequency_hz;
	bool fhss;
	bool continuous;
	bool cad_listen;     /**< Continuous RX armed through the CAD duty cycle. */
	bool custom_rx_only; /**< Receive policy captured at operation admission. */
	bool terminal;       /* True only when this notification ends the operation. */
	struct lp0_communication_params params;
	uint8_t fhss_sync_word[4]; /* Backing storage for the captured FHSS parameters. */
	size_t frame_len;
	int64_t started_at_ms;
	int64_t deadline_ms;
	int64_t completed_at_ms;
	struct lp0_scan_config scan_config; /**< Captured policy, valid for SCAN only. */
	struct lp0_scan_result scan;        /**< Captured observations, valid for SCAN only. */
};

#ifdef __cplusplus
}
#endif

#endif /* LP0_SCAN_TYPES_H */
