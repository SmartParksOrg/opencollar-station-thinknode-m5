/*
 * Builds the firmware's own line writer for the host and prints lines for
 * test_firmware_lines.py. Every value is synthetic.
 *
 * Output: the station EUI of a made-up MAC on the first line, then one station line per
 * case.
 */

#include <stdio.h>
#include <stdlib.h>

#include "station_line.h"

static const uint8_t MAC[6] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xAB};

static void emit(const station_line_t *line)
{
    char out[STATION_LINE_MAX_CHARS];
    if (station_line_format(line, out, sizeof(out)) <= 0) {
        fprintf(stderr, "no line for a frame of %zu bytes\n", line->size);
        exit(1);
    }
    fputs(out, stdout);
}

int main(void)
{
    char eui[STATION_EUI_CHARS + 1];
    station_eui_from_mac(MAC, eui);
    printf("%s\n", eui);

    uint8_t frame[STATION_LINE_FRAME_MAX_BYTES];
    for (size_t i = 0; i < sizeof(frame); i++) {
        frame[i] = (uint8_t)(i * 7 + 3);
    }
    frame[0] = 0x40; /* looks like an unconfirmed LoRaWAN uplink */

    station_line_t line = {
        .station_eui = eui,
        .unix_seconds = 143, /* no clock: the uptime */
        .time_source = "none",
        .mode = "lp1",
        .sequence = 0,
        .frequency_hz = 868100000,
        .spreading_factor = 9,
        .bandwidth_khz = 125,
        .rssi_dbm = -108,
        .snr_db = -4,
        .data = frame,
        .size = 23,
    };
    emit(&line);

    /* The LP0 discovery channel, a frame of 24 bytes: base64 without padding. */
    line.sequence = 1;
    line.mode = "lp0";
    line.frequency_hz = 869150000;
    line.spreading_factor = 7;
    line.bandwidth_khz = 250;
    line.rssi_dbm = -61;
    line.snr_db = 9;
    line.size = 24;
    emit(&line);

    /* The longest frame, with a time from a host. */
    line.sequence = 4294967295u;
    line.unix_seconds = 1796208136;
    line.time_source = "host";
    line.size = STATION_LINE_FRAME_MAX_BYTES;
    emit(&line);

    /* A short LP0 transport frame: a valid line, but no LoRaWAN uplink. */
    line.sequence = 3;
    line.size = 5;
    emit(&line);

    /* A frame received in an LP0 session carries the `lp0` object. */
    line.sequence = 4;
    line.size = 23;
    line.lp0_version = 6;
    line.lp0_source_eui = "A0A1A2A3A4A5A6A7";
    line.lp0_session = 7;
    line.lp0_window = 2;
    line.lp0_slot = 1;
    emit(&line);
    line.lp0_version = 0;

    /* A station that knows where it is says so, south and west included. */
    line.sequence = 5;
    line.has_position = true;
    line.latitude_e7 = -338500000;
    line.longitude_e7 = -5000000;
    emit(&line);
    line.has_position = false;

    /* What the writer must refuse. */
    char out[STATION_LINE_MAX_CHARS];
    line.size = 0;
    if (station_line_format(&line, out, sizeof(out)) != -1) {
        return 2;
    }
    line.size = STATION_LINE_FRAME_MAX_BYTES + 1;
    if (station_line_format(&line, out, sizeof(out)) != -1) {
        return 3;
    }
    line.size = 23;
    if (station_line_format(&line, out, 64) != -1) {
        return 4;
    }
    return 0;
}
