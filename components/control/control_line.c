/*
 * The lines of the station's command protocol, see control_line.h. C library only.
 */

#include "control_line.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint16_t control_line_crc(const char *bytes, size_t length)
{
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < length; i++) {
        crc ^= (uint16_t)((uint8_t)bytes[i] << 8);
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

int control_line_parse(char *line, control_request_t *request)
{
    line[strcspn(line, "\r\n")] = '\0';
    while (*line == ' ') {
        line++;
    }
    if (*line == '\0') {
        return -1;
    }
    if (*line != '#') {
        *request = (control_request_t){.framed = false, .id = 0, .text = line};
        return 0;
    }
    /* "#<id> <text>*<four hex digits>" */
    char *star = strrchr(line, '*');
    char *end = NULL;
    if (star == NULL || strlen(star + 1) != 4) {
        return -2;
    }
    const unsigned long crc = strtoul(star + 1, &end, 16);
    if (*end != '\0' || crc != control_line_crc(line, (size_t)(star - line))) {
        return -2;
    }
    *star = '\0';
    const unsigned long id = strtoul(line + 1, &end, 10);
    if (end == line + 1 || *end != ' ' || end[1] == '\0') {
        return -2;
    }
    *request = (control_request_t){.framed = true, .id = (uint32_t)id, .text = end + 1};
    return 0;
}

int control_line_format(char *out, size_t out_size, uint32_t id, const char *text)
{
    const int length = snprintf(out, out_size, "#%lu %s", (unsigned long)id, text);
    if (length < 0 || (size_t)length + 6 >= out_size) {
        return -1;
    }
    const int tail = snprintf(out + length, out_size - (size_t)length, "*%04X\n",
                              (unsigned)control_line_crc(out, (size_t)length));
    return length + tail;
}
