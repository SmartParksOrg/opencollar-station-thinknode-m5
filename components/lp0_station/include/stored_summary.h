/*
 * What the stored frames of a station are, in a few numbers for the log screen: from how
 * many trackers they came and when the newest was received. It is read from the station
 * lines themselves, so it is right after a restart too.
 *
 * C library only: the host tests run it.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** How many different trackers are told apart; with more, `more_trackers` says so. */
#define STORED_SUMMARY_TRACKERS 32
#define STORED_SUMMARY_EUI_CHARS 16

typedef struct {
    char trackers[STORED_SUMMARY_TRACKERS][STORED_SUMMARY_EUI_CHARS];
    uint32_t tracker_count;
    bool more_trackers;       /**< frames of more trackers than are told apart */
    bool has_newest;
    int64_t newest_seconds;   /**< the time of the newest frame, as its station line gives it */
} stored_summary_t;

void stored_summary_reset(stored_summary_t *summary);

/** Count one stored station line, ending in a zero byte. A line without an `lp0` object adds no tracker. */
void stored_summary_add(stored_summary_t *summary, const char *line);

#ifdef __cplusplus
}
#endif
