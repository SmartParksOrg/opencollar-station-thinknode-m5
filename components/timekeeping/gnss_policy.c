/*
 * When the GNSS receiver looks for a fix, see gnss_policy.h. Plain C.
 */

#include "gnss_policy.h"

const gnss_policy_settings_t GNSS_POLICY_DEFAULTS = {.cold_seconds = 200, .hot_seconds = 65, .hot_retries = 4};

bool gnss_policy_settings_ok(const gnss_policy_settings_t *settings)
{
    return settings->cold_seconds >= GNSS_POLICY_COLD_S_MIN && settings->cold_seconds <= GNSS_POLICY_COLD_S_MAX &&
           settings->hot_seconds >= GNSS_POLICY_HOT_S_MIN && settings->hot_seconds <= GNSS_POLICY_HOT_S_MAX &&
           settings->hot_seconds <= settings->cold_seconds && settings->hot_retries <= GNSS_POLICY_HOT_RETRIES_MAX;
}

bool gnss_policy_next_is_hot(const gnss_policy_t *policy, const gnss_policy_settings_t *settings, int64_t now_s)
{
    return policy->had_fix && now_s - policy->last_fix_s <= GNSS_POLICY_HOT_MAX_AGE_S &&
           policy->hot_failures < settings->hot_retries;
}

uint32_t gnss_policy_next_seconds(const gnss_policy_t *policy, const gnss_policy_settings_t *settings, int64_t now_s)
{
    return gnss_policy_next_is_hot(policy, settings, now_s) ? settings->hot_seconds : settings->cold_seconds;
}

uint32_t gnss_policy_begin(gnss_policy_t *policy, const gnss_policy_settings_t *settings, int64_t now_s)
{
    policy->hot = gnss_policy_next_is_hot(policy, settings, now_s);
    policy->searching = true;
    policy->since_s = now_s;
    return policy->hot ? settings->hot_seconds : settings->cold_seconds;
}

bool gnss_policy_timed_out(const gnss_policy_t *policy, const gnss_policy_settings_t *settings, int64_t now_s)
{
    return policy->searching && now_s - policy->since_s >= (policy->hot ? settings->hot_seconds : settings->cold_seconds);
}

uint32_t gnss_policy_fix(gnss_policy_t *policy, int64_t now_s)
{
    const uint32_t took = policy->searching && now_s > policy->since_s ? (uint32_t)(now_s - policy->since_s) : 0;
    policy->had_fix = true;
    policy->last_fix_s = now_s;
    policy->hot_failures = 0;
    policy->cold_failures = 0;
    policy->searching = false;
    policy->not_before_s = now_s;
    return took;
}

void gnss_policy_failed(gnss_policy_t *policy, int64_t now_s)
{
    if (!policy->searching) {
        return;
    }
    policy->searching = false;
    policy->not_before_s = now_s;
    if (policy->hot) {
        if (policy->hot_failures < UINT8_MAX) {
            policy->hot_failures++;
        }
        return;
    }
    if (policy->cold_failures < UINT8_MAX) {
        policy->cold_failures++;
    }
    if (policy->cold_failures >= GNSS_POLICY_COLD_BEFORE_WAIT) {
        /* Ten minutes, then twenty, forty, and an hour from then on. */
        const unsigned doublings = policy->cold_failures - GNSS_POLICY_COLD_BEFORE_WAIT;
        const int64_t wait = doublings >= 3 ? GNSS_POLICY_LONGEST_WAIT_S : (int64_t)GNSS_POLICY_FIRST_WAIT_S << doublings;
        policy->not_before_s = now_s + (wait < GNSS_POLICY_LONGEST_WAIT_S ? wait : GNSS_POLICY_LONGEST_WAIT_S);
    }
}

bool gnss_policy_may_begin(const gnss_policy_t *policy, int64_t now_s)
{
    return !policy->battery_low && now_s >= policy->not_before_s;
}

bool gnss_policy_battery_allows(gnss_policy_t *policy, uint16_t battery_mv, bool usb_power)
{
    if (usb_power || battery_mv == 0 || battery_mv >= GNSS_POLICY_BATTERY_GO_MV) {
        policy->battery_low = false;
    } else if (battery_mv < GNSS_POLICY_BATTERY_STOP_MV) {
        policy->battery_low = true;
    }
    return !policy->battery_low;
}
