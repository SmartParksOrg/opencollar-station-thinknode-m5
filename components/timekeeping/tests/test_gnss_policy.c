/*
 * Host test of the GNSS fix policy: hot and cold fixes, their retries, the waits after cold
 * fixes that fail, and the battery.
 */

#include <stdio.h>

#include "gnss_policy.h"

static int s_checks;
static int s_failures;

#define CHECK(condition)                                                \
    do {                                                                \
        s_checks++;                                                     \
        if (!(condition)) {                                             \
            s_failures++;                                               \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        }                                                               \
    } while (0)

int main(void)
{
    const gnss_policy_settings_t settings = GNSS_POLICY_DEFAULTS;
    gnss_policy_t policy = {0};
    int64_t now = 10;

    CHECK(gnss_policy_settings_ok(&settings));
    CHECK(settings.cold_seconds == 200 && settings.hot_seconds == 65 && settings.hot_retries == 4);

    /* The first fix after a start is a cold one, with the long time. */
    CHECK(!gnss_policy_next_is_hot(&policy, &settings, now) && gnss_policy_next_seconds(&policy, &settings, now) == 200);
    CHECK(gnss_policy_begin(&policy, &settings, now) == 200 && policy.searching && !policy.hot);
    CHECK(!gnss_policy_timed_out(&policy, &settings, now + 199) && gnss_policy_timed_out(&policy, &settings, now + 200));
    now += 42;
    CHECK(gnss_policy_fix(&policy, now) == 42 && policy.had_fix && !policy.searching);
    /* A fix while nothing was searched for, as from a receiver that stays awake, took no time. */
    CHECK(gnss_policy_fix(&policy, now + 1) == 0);

    /* The next one is hot, with the short time. */
    now += 600;
    CHECK(gnss_policy_may_begin(&policy, now));
    CHECK(gnss_policy_begin(&policy, &settings, now) == 65 && policy.hot);
    CHECK(!gnss_policy_timed_out(&policy, &settings, now + 64) && gnss_policy_timed_out(&policy, &settings, now + 65));

    /* Four hot fixes fail: the fifth try is a cold one. A failed hot fix makes nothing wait. */
    for (int i = 1; i <= 4; i++) {
        now += 65;
        gnss_policy_failed(&policy, now);
        CHECK(policy.hot_failures == i && gnss_policy_may_begin(&policy, now));
        CHECK(gnss_policy_next_is_hot(&policy, &settings, now) == (i < 4));
        now += 60;
        gnss_policy_begin(&policy, &settings, now);
    }
    CHECK(!policy.hot);
    /* A failure that is told twice counts once. */
    now += 200;
    gnss_policy_failed(&policy, now);
    gnss_policy_failed(&policy, now);
    CHECK(policy.cold_failures == 1 && gnss_policy_may_begin(&policy, now));

    /* Two more cold failures: from the third on the next search waits, ten minutes at first. */
    gnss_policy_begin(&policy, &settings, now);
    gnss_policy_failed(&policy, now + 200);
    CHECK(gnss_policy_may_begin(&policy, now + 200));
    now += 400;
    gnss_policy_begin(&policy, &settings, now);
    now += 200;
    gnss_policy_failed(&policy, now);
    CHECK(policy.cold_failures == 3);
    CHECK(!gnss_policy_may_begin(&policy, now + 599) && gnss_policy_may_begin(&policy, now + 600));
    /* Then twenty and forty minutes, and an hour from then on. */
    static const int WAITS[] = {1200, 2400, 3600, 3600, 3600};
    for (int i = 0; i < 5; i++) {
        now += 4000;
        CHECK(gnss_policy_begin(&policy, &settings, now) == 200);
        now += 200;
        gnss_policy_failed(&policy, now);
        CHECK(!gnss_policy_may_begin(&policy, now + WAITS[i] - 1) && gnss_policy_may_begin(&policy, now + WAITS[i]));
    }
    /* Failures without end do not wrap the count round. */
    for (int i = 0; i < 300; i++) {
        gnss_policy_begin(&policy, &settings, now);
        gnss_policy_failed(&policy, now);
    }
    CHECK(policy.cold_failures == 255 && !gnss_policy_may_begin(&policy, now + 3599));

    /* A fix ends the waiting and the counting. */
    now += 5000;
    gnss_policy_begin(&policy, &settings, now);
    CHECK(gnss_policy_fix(&policy, now + 30) == 30);
    now += 30;
    CHECK(policy.cold_failures == 0 && policy.hot_failures == 0 && gnss_policy_may_begin(&policy, now));
    CHECK(gnss_policy_next_is_hot(&policy, &settings, now + GNSS_POLICY_HOT_MAX_AGE_S));
    /* After a long sleep the receiver's knowledge is stale: a cold fix at once. */
    CHECK(!gnss_policy_next_is_hot(&policy, &settings, now + GNSS_POLICY_HOT_MAX_AGE_S + 1));
    CHECK(gnss_policy_next_seconds(&policy, &settings, now + GNSS_POLICY_HOT_MAX_AGE_S + 1) == 200);

    /* No hot tries at all, when the user sets it so. */
    const gnss_policy_settings_t cold_only = {.cold_seconds = 120, .hot_seconds = 60, .hot_retries = 0};
    CHECK(gnss_policy_settings_ok(&cold_only) && gnss_policy_next_seconds(&policy, &cold_only, now + 60) == 120);

    /* The battery: stop below 3.3 V, go again from 3.5 V, and never stop on USB or without a reading. */
    CHECK(gnss_policy_battery_allows(&policy, 3300, false) && gnss_policy_may_begin(&policy, now));
    CHECK(!gnss_policy_battery_allows(&policy, 3299, false) && !gnss_policy_may_begin(&policy, now));
    CHECK(!gnss_policy_battery_allows(&policy, 3499, false));
    CHECK(gnss_policy_battery_allows(&policy, 3500, false) && gnss_policy_may_begin(&policy, now));
    CHECK(!gnss_policy_battery_allows(&policy, 3000, false));
    CHECK(gnss_policy_battery_allows(&policy, 3000, true));
    CHECK(!gnss_policy_battery_allows(&policy, 3000, false) && gnss_policy_battery_allows(&policy, 0, false));

    /* Settings that cannot be used. */
    gnss_policy_settings_t bad = settings;
    bad.hot_seconds = 201;
    CHECK(!gnss_policy_settings_ok(&bad));
    bad = settings;
    bad.cold_seconds = 29;
    CHECK(!gnss_policy_settings_ok(&bad));
    bad = settings;
    bad.cold_seconds = 601;
    CHECK(!gnss_policy_settings_ok(&bad));
    bad = settings;
    bad.hot_seconds = 9;
    CHECK(!gnss_policy_settings_ok(&bad));
    bad = settings;
    bad.hot_retries = 11;
    CHECK(!gnss_policy_settings_ok(&bad));

    printf("%d checks, %d failures\n", s_checks, s_failures);
    return s_failures == 0 ? 0 : 1;
}
