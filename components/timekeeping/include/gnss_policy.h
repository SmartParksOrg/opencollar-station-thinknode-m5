/*
 * When the GNSS receiver looks for a fix, and for how long (docs/decisions.md, D114).
 *
 * A fix that follows a recent one is quick: the receiver still knows where the satellites
 * are. That is a hot fix, and it gets a short time. A first fix, or one after a long sleep
 * or after hot fixes that failed, is a cold fix and gets a long time. Cold fixes that keep
 * failing are tried less and less often, and nothing is tried on a battery that is nearly empty.
 *
 * C library only: it decides and touches nothing. The host tests walk through it.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The receiver's knowledge of the satellites is good for about this long after a fix. */
#define GNSS_POLICY_HOT_MAX_AGE_S     7200
/* After this many failed cold fixes in a row the next ones wait longer. */
#define GNSS_POLICY_COLD_BEFORE_WAIT  3
#define GNSS_POLICY_FIRST_WAIT_S      600    /* the wait after that, doubled by every further failure */
#define GNSS_POLICY_LONGEST_WAIT_S    3600
/* On the battery alone: no fix below the first voltage, and again from the second. */
#define GNSS_POLICY_BATTERY_STOP_MV   3300
#define GNSS_POLICY_BATTERY_GO_MV     3500

#define GNSS_POLICY_COLD_S_MIN        30
#define GNSS_POLICY_COLD_S_MAX        600
#define GNSS_POLICY_HOT_S_MIN         10
#define GNSS_POLICY_HOT_S_MAX         300
#define GNSS_POLICY_HOT_RETRIES_MAX   10

/** What a user sets. */
typedef struct {
    uint16_t cold_seconds;  /**< the longest search for a cold fix */
    uint16_t hot_seconds;   /**< the longest search for a hot fix; not longer than a cold one */
    uint8_t hot_retries;    /**< failed hot fixes in a row before the next one is a cold fix; 0: never try hot */
} gnss_policy_settings_t;

/** The defaults: 200 s cold, 65 s hot, 4 hot tries. */
extern const gnss_policy_settings_t GNSS_POLICY_DEFAULTS;

/** True when the three values can be used together. */
bool gnss_policy_settings_ok(const gnss_policy_settings_t *settings);

typedef struct {
    bool had_fix;
    int64_t last_fix_s;     /**< on the clock the caller uses throughout */
    uint8_t hot_failures;   /**< in a row */
    uint8_t cold_failures;  /**< in a row */
    bool searching;         /**< a search was begun and has not ended */
    bool hot;               /**< that search, or the last one, is a hot fix */
    int64_t since_s;        /**< when that search began */
    int64_t not_before_s;   /**< no new search before this moment */
    bool battery_low;
} gnss_policy_t;

/** Whether a search begun at `now_s` would be a hot fix. */
bool gnss_policy_next_is_hot(const gnss_policy_t *policy, const gnss_policy_settings_t *settings, int64_t now_s);

/** The time a search begun at `now_s` would get, in seconds. */
uint32_t gnss_policy_next_seconds(const gnss_policy_t *policy, const gnss_policy_settings_t *settings, int64_t now_s);

/** A search begins. Returns the seconds it may take. */
uint32_t gnss_policy_begin(gnss_policy_t *policy, const gnss_policy_settings_t *settings, int64_t now_s);

/** True when the search that was begun has used up its time. */
bool gnss_policy_timed_out(const gnss_policy_t *policy, const gnss_policy_settings_t *settings, int64_t now_s);

/** The receiver has a fix. Ends a search; returns the seconds it took, 0 when none was going on. */
uint32_t gnss_policy_fix(gnss_policy_t *policy, int64_t now_s);

/** The search ended without a fix. */
void gnss_policy_failed(gnss_policy_t *policy, int64_t now_s);

/** True when a new search may begin at `now_s`: not while cold fixes that failed make it wait. */
bool gnss_policy_may_begin(const gnss_policy_t *policy, int64_t now_s);

/**
 * Whether the battery allows a search. `battery_mv` is 0 when it is not known, which allows;
 * power from USB always allows.
 */
bool gnss_policy_battery_allows(gnss_policy_t *policy, uint16_t battery_mv, bool usb_power);

#ifdef __cplusplus
}
#endif
