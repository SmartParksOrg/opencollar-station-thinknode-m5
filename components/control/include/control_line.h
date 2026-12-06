/*
 * The lines of the station's command protocol, see protocol/serial.md.
 *
 * A framed line is "#<id> <text>*<CRC>": the id pairs a reply with its request, and the
 * CRC, four hex digits of CRC-16/CCITT-FALSE over everything before the '*', lets either
 * side drop a damaged line. The same lines travel over USB serial now and BLE later.
 *
 * C library only, so the host tests build this file.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** A reply line holds at most one station line and a short prefix. */
#define CONTROL_LINE_MAX_CHARS 1024

typedef struct {
    bool framed;      /**< false for a line a person typed, without id and CRC */
    uint32_t id;
    const char *text; /**< the command and its arguments, inside the line that was parsed */
} control_request_t;

uint16_t control_line_crc(const char *bytes, size_t length);

/**
 * Take a received line apart, in place: line ends are cut off and a framed line is ended
 * before its '*'. Returns 0, -1 for an empty line, -2 for a framed line that is damaged.
 */
int control_line_parse(char *line, control_request_t *request);

/**
 * Write "#<id> <text>*<CRC>\n" into `out`. Returns its length, or -1 when it does not fit.
 */
int control_line_format(char *out, size_t out_size, uint32_t id, const char *text);

#ifdef __cplusplus
}
#endif
