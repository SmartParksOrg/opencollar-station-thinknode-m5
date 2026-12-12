/*
 * What time it is, and how the station knows. A station starts without a clock and
 * counts from its start; a host, the RTC or GNSS then give it the time.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#include "gnss_policy.h"

#ifdef __cplusplus
extern "C" {
#endif

/** In rising order of trust. */
typedef enum {
    TIMEKEEPING_NONE, /**< no clock: the "time" is the uptime */
    TIMEKEEPING_HOST, /**< a host said so over the command protocol */
    TIMEKEEPING_RTC,  /**< the board's clock chip, set earlier from a better source */
    TIMEKEEPING_GNSS,
} timekeeping_source_t;

/** Dates before 2024 are not believed, by the station or by Protect. */
#define TIMEKEEPING_EARLIEST_UNIX 1704067200LL

/**
 * Take the time from a source, as of now. A source of lower trust than the one in use is
 * refused, and so is a date before 2024. Returns true when the time was taken.
 */
bool timekeeping_set(int64_t unix_seconds, timekeeping_source_t source);

/** The Unix time at a moment of the uptime clock, and where it comes from. */
int64_t timekeeping_unix_at(int64_t uptime_us, timekeeping_source_t *source);

int64_t timekeeping_now(timekeeping_source_t *source);

/**
 * Start the board's time sources: read the clock chip, and listen to the GNSS receiver.
 * From then on a time taken from a host or from GNSS is also written to the clock chip.
 * A source that does not answer is logged and left out; the station works without it.
 * `battery_mv` and `usb_power` say how the battery is, for the receiver's fix policy
 * (gnss_policy.h); either may be NULL, and a voltage of 0 means "not known".
 */
void timekeeping_start(uint16_t (*battery_mv)(void), bool (*usb_power)(void));

/** Where the station is, by GNSS. Returns false when there has been no fix since start. */
bool timekeeping_position(int32_t *latitude_e7, int32_t *longitude_e7, int64_t *age_seconds);

/** How the GNSS receiver is doing. */
typedef enum {
    TIMEKEEPING_GNSS_ABSENT,    /**< no receiver is heard on its serial lines: none there, or switched off */
    TIMEKEEPING_GNSS_SEARCHING, /**< the receiver talks, and has no fix yet */
    TIMEKEEPING_GNSS_FIX,       /**< time and position are fresh */
    TIMEKEEPING_GNSS_ASLEEP,    /**< it had a fix and sleeps to save power; the position ages */
    TIMEKEEPING_GNSS_LOST,      /**< it found no fix in its search time and sleeps until the next search */
    TIMEKEEPING_GNSS_OFF,       /**< the GPS switch on the case is off: the receiver sleeps until it is on again */
    TIMEKEEPING_GNSS_BATTERY,   /**< the battery is nearly empty: the receiver sleeps until it is charged */
} timekeeping_gnss_state_t;

typedef struct {
    timekeeping_gnss_state_t state;
    int64_t state_seconds;  /**< how long it has been in this state */
    uint8_t satellites;     /**< used in the fix, by the receiver's last report */
    uint16_t accuracy_m;    /**< how far the position may be off, in metres, from the receiver's HDOP; 0 when not known */
} timekeeping_gnss_t;

void timekeeping_gnss(timekeeping_gnss_t *gnss);

/**
 * Whether the GNSS receiver stays awake. By default it sleeps half an hour after a fix, to
 * save power; awake it gives a fresh position every second. The choice is kept across a
 * restart. Call timekeeping_gnss_set_always_on() after the default NVS partition is ready.
 */
bool timekeeping_gnss_always_on(void);
esp_err_t timekeeping_gnss_set_always_on(bool always_on);

/**
 * Ask for a new fix now: a receiver that sleeps wakes up, looks for a fix, and sleeps again
 * when it has one or its time is over. The fix shows in timekeeping_position() with a small age.
 * Returns the seconds the search may still take, and 0 when there will be none now: no
 * receiver, the GPS switch off, the battery low, or cold fixes that failed and make it wait.
 */
uint32_t timekeeping_gnss_request_fix(void);

/** How the search for a fix goes, and what it is set to. */
typedef struct {
    gnss_policy_settings_t settings;
    bool searching;         /**< a search is going on */
    bool hot;               /**< that search, or the next one, is for a hot fix */
    uint8_t hot_failures;   /**< in a row */
    uint8_t cold_failures;  /**< in a row */
    uint32_t wait_seconds;  /**< no new search for this long, after cold fixes that failed; 0 for none */
    bool battery_low;
    bool has_last;          /**< a search has ended in a fix since start: the two fields below count */
    uint32_t last_seconds;  /**< how long that search took */
    bool last_hot;
} timekeeping_gnss_search_t;

void timekeeping_gnss_search(timekeeping_gnss_search_t *search);

/** Keep new search times. Refused with ESP_ERR_INVALID_ARG when they cannot be used together. */
esp_err_t timekeeping_gnss_set_policy(const gnss_policy_settings_t *settings);

/** "absent", "searching", "fix", "asleep", "lost", "off" or "battery". */
const char *timekeeping_gnss_state_name(timekeeping_gnss_state_t state);

/** "none", "host", "rtc" or "gnss", as written in a station line. */
const char *timekeeping_source_name(timekeeping_source_t source);

#ifdef __cplusplus
}
#endif
