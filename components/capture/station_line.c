/*
 * The station line: one received frame as one line of JSON, as defined in
 * protocol/station-line.md. C library only; see station_line.h.
 */

#include "station_line.h"

#include <inttypes.h>
#include <stdio.h>
#include <time.h>

static const char HEX[] = "0123456789ABCDEF";
static const char BASE64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

void station_eui_from_mac(const uint8_t mac[6], char eui[STATION_EUI_CHARS + 1])
{
    const uint8_t bytes[8] = {mac[0], mac[1], mac[2], 0xFF, 0xFE, mac[3], mac[4], mac[5]};
    for (int i = 0; i < 8; i++) {
        eui[2 * i] = HEX[bytes[i] >> 4];
        eui[2 * i + 1] = HEX[bytes[i] & 0x0F];
    }
    eui[STATION_EUI_CHARS] = '\0';
}

/* Base64 with padding. Returns the number of characters, or -1 when they do not fit. */
static int base64_encode(const uint8_t *data, size_t size, char *out, size_t out_size)
{
    const size_t needed = 4 * ((size + 2) / 3);
    if (needed + 1 > out_size) {
        return -1;
    }
    size_t o = 0;
    for (size_t i = 0; i < size; i += 3) {
        const size_t left = size - i;
        const uint32_t group = (uint32_t)data[i] << 16 | (left > 1 ? (uint32_t)data[i + 1] << 8 : 0) |
                               (left > 2 ? (uint32_t)data[i + 2] : 0);
        out[o++] = BASE64[group >> 18];
        out[o++] = BASE64[(group >> 12) & 0x3F];
        out[o++] = left > 1 ? BASE64[(group >> 6) & 0x3F] : '=';
        out[o++] = left > 2 ? BASE64[group & 0x3F] : '=';
    }
    out[o] = '\0';
    return (int)o;
}

int station_line_format(const station_line_t *line, char *out, size_t out_size)
{
    if (line->size == 0 || line->size > STATION_LINE_FRAME_MAX_BYTES) {
        return -1;
    }
    char data[4 * ((STATION_LINE_FRAME_MAX_BYTES + 2) / 3) + 1];
    if (base64_encode(line->data, line->size, data, sizeof(data)) < 0) {
        return -1;
    }
    const time_t seconds = (time_t)line->unix_seconds;
    struct tm utc;
    char time_text[sizeof("2026-12-02T10:42:16Z")];
    if (gmtime_r(&seconds, &utc) == NULL ||
        strftime(time_text, sizeof(time_text), "%Y-%m-%dT%H:%M:%SZ", &utc) != sizeof(time_text) - 1) {
        return -1;
    }
    /* The station's own position, in degrees with seven decimals, when it has a fix. */
    char position[64] = "";
    if (line->has_position) {
        const int64_t latitude = line->latitude_e7, longitude = line->longitude_e7;
        snprintf(position, sizeof(position), ", \"lat\": %s%" PRId64 ".%07" PRId64 ", \"lon\": %s%" PRId64 ".%07" PRId64,
                 latitude < 0 ? "-" : "", (latitude < 0 ? -latitude : latitude) / 10000000,
                 (latitude < 0 ? -latitude : latitude) % 10000000, longitude < 0 ? "-" : "",
                 (longitude < 0 ? -longitude : longitude) / 10000000, (longitude < 0 ? -longitude : longitude) % 10000000);
    }
    /* Every text field comes from the firmware itself and holds nothing JSON must escape. */
    const int length = snprintf(
        out, out_size,
        "{\"gatewayEui\": \"%s\", \"rxpk\": {\"time\": \"%s\", \"tmst\": %" PRId64 ", \"freq\": %" PRIu32 ".%06" PRIu32
        ", \"chan\": 0, \"rfch\": 0, \"stat\": 1, \"modu\": \"LORA\", \"datr\": \"SF%uBW%u\", \"codr\": \"4/5\""
        ", \"rssi\": %d, \"lsnr\": %d, \"size\": %u, \"data\": \"%s\"}"
        ", \"station\": {\"v\": 1, \"seq\": %" PRIu32 ", \"time_source\": \"%s\", \"mode\": \"%s\"%s}",
        line->station_eui, time_text, line->unix_seconds, line->frequency_hz / 1000000, line->frequency_hz % 1000000,
        (unsigned)line->spreading_factor, (unsigned)line->bandwidth_khz, (int)line->rssi_dbm, (int)line->snr_db,
        (unsigned)line->size, data, line->sequence, line->time_source, line->mode, position);
    if (length < 0 || (size_t)length >= out_size) {
        return -1;
    }
    /* The keys of the `lp0` object are those the collar firmware's station writes. */
    int tail;
    if (line->lp0_version != 0) {
        tail = snprintf(out + length, out_size - (size_t)length,
                        ", \"lp0\": {\"version\": %u, \"source_eui\": \"%s\", \"session\": %" PRIu32
                        ", \"window\": %u, \"slot\": %u}}\n",
                        (unsigned)line->lp0_version, line->lp0_source_eui, line->lp0_session, (unsigned)line->lp0_window,
                        (unsigned)line->lp0_slot);
    } else {
        tail = snprintf(out + length, out_size - (size_t)length, "}\n");
    }
    if (tail < 0 || (size_t)(length + tail) >= out_size) {
        return -1;
    }
    return length + tail;
}
