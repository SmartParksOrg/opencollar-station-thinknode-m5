/*
 * A summary of the stored frames, see stored_summary.h. C library only.
 */

#include "stored_summary.h"

#include <stdlib.h>
#include <string.h>

/* The two fields of a station line that are read here, as station_line.c writes them. */
#define KEY_TIME   "\"tmst\": "
#define KEY_SOURCE "\"source_eui\": \""

void stored_summary_reset(stored_summary_t *summary)
{
    memset(summary, 0, sizeof(*summary));
}

void stored_summary_add(stored_summary_t *summary, const char *line)
{
    const char *time = strstr(line, KEY_TIME);
    if (time != NULL) {
        const int64_t seconds = strtoll(time + strlen(KEY_TIME), NULL, 10);
        if (!summary->has_newest || seconds > summary->newest_seconds) {
            summary->has_newest = true;
            summary->newest_seconds = seconds;
        }
    }
    const char *source = strstr(line, KEY_SOURCE);
    if (source == NULL) {
        return;
    }
    source += strlen(KEY_SOURCE);
    if (strnlen(source, STORED_SUMMARY_EUI_CHARS) < STORED_SUMMARY_EUI_CHARS) {
        return;
    }
    for (uint32_t i = 0; i < summary->tracker_count; i++) {
        if (memcmp(summary->trackers[i], source, STORED_SUMMARY_EUI_CHARS) == 0) {
            return;
        }
    }
    if (summary->tracker_count == STORED_SUMMARY_TRACKERS) {
        summary->more_trackers = true;
        return;
    }
    memcpy(summary->trackers[summary->tracker_count++], source, STORED_SUMMARY_EUI_CHARS);
}
