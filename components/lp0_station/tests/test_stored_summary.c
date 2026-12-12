/*
 * Host tests of the summary of stored frames, on station lines made by the firmware's own
 * formatter. The frames are synthetic.
 */

#include <stdio.h>
#include <string.h>

#include "station_line.h"
#include "stored_summary.h"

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

/* A stored frame of tracker `number`, received at `seconds`; number 0 is a passive frame without a sender. */
static const char *make_line(unsigned number, int64_t seconds)
{
    static char line[STATION_LINE_MAX_CHARS];
    static const uint8_t frame[] = {0x40, 0x01, 0x02, 0x03, 0x04, 0x00, 0x05, 0x00, 0x1D, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE};
    char source[17];
    snprintf(source, sizeof(source), "A0A1A2A3A4A5%04X", number);
    const station_line_t fields = {
        .station_eui = "0123456789ABCDEF",
        .unix_seconds = seconds,
        .time_source = "gnss",
        .mode = number == 0 ? "lp1" : "lp0",
        .sequence = 7,
        .frequency_hz = 869150000,
        .spreading_factor = 9,
        .bandwidth_khz = 125,
        .rssi_dbm = -40,
        .snr_db = 9,
        .data = frame,
        .size = sizeof(frame),
        .lp0_version = number == 0 ? 0 : 6,
        .lp0_source_eui = number == 0 ? NULL : source,
        .lp0_session = number,
    };
    CHECK(station_line_format(&fields, line, sizeof(line)) > 0);
    return line;
}

int main(void)
{
    static stored_summary_t summary;
    stored_summary_reset(&summary);
    CHECK(summary.tracker_count == 0 && !summary.has_newest && !summary.more_trackers);

    /* Three frames of one tracker and one of another: two trackers, and the newest time. */
    stored_summary_add(&summary, make_line(1, 1765540000));
    stored_summary_add(&summary, make_line(1, 1765540002));
    stored_summary_add(&summary, make_line(2, 1765540900));
    stored_summary_add(&summary, make_line(1, 1765540004));
    CHECK(summary.tracker_count == 2 && summary.has_newest && summary.newest_seconds == 1765540900);

    /* A passive frame has a time and no sender. */
    stored_summary_add(&summary, make_line(0, 1765541000));
    CHECK(summary.tracker_count == 2 && summary.newest_seconds == 1765541000);

    /* Text that is no station line changes nothing. */
    stored_summary_add(&summary, "");
    stored_summary_add(&summary, "\"source_eui\": \"ABC");
    CHECK(summary.tracker_count == 2 && summary.newest_seconds == 1765541000);

    /* More trackers than are told apart: the count stops and says so. */
    for (unsigned i = 3; i <= STORED_SUMMARY_TRACKERS; i++) {
        stored_summary_add(&summary, make_line(i, 1765541000));
    }
    CHECK(summary.tracker_count == STORED_SUMMARY_TRACKERS && !summary.more_trackers);
    stored_summary_add(&summary, make_line(900, 1765541000));
    CHECK(summary.tracker_count == STORED_SUMMARY_TRACKERS && summary.more_trackers);

    stored_summary_reset(&summary);
    CHECK(summary.tracker_count == 0 && !summary.has_newest && !summary.more_trackers);

    printf("%d checks, %d failures\n", s_checks, s_failures);
    return s_failures == 0 ? 0 : 1;
}
