/*
 * What time it is, and how the station knows. A station starts without a clock and
 * counts from its start; a host, the RTC or GNSS then give it the time.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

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

/** "none", "host", "rtc" or "gnss", as written in a station line. */
const char *timekeeping_source_name(timekeeping_source_t source);

#ifdef __cplusplus
}
#endif
