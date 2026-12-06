/*
 * What the e-paper shows, see screen.h. C library only.
 */

#include "screen.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static void set_pixel(uint8_t *picture, int x, int y, bool black)
{
    const uint8_t bit = (uint8_t)(0x80 >> (x % 8));
    if (black) {
        picture[y * SCREEN_ROW_BYTES + x / 8] |= bit;
    } else {
        picture[y * SCREEN_ROW_BYTES + x / 8] &= (uint8_t)~bit;
    }
}

/* One row of text. Inverted is white on black, for the title. */
static void draw_text(uint8_t *picture, const uint8_t *font, int row, const char *text, bool inverted)
{
    const int top = row * SCREEN_FONT_HEIGHT;
    for (int column = 0; column < SCREEN_COLUMNS; column++) {
        char c = *text != '\0' ? *text++ : ' ';
        if (c < ' ' || c > '~') {
            c = '?';
        }
        const int glyph = c - ' ';
        const int glyph_x = (glyph % SCREEN_FONT_PER_ROW) * SCREEN_FONT_WIDTH;
        const int glyph_y = (glyph / SCREEN_FONT_PER_ROW) * SCREEN_FONT_HEIGHT;
        for (int y = 0; y < SCREEN_FONT_HEIGHT; y++) {
            for (int x = 0; x < SCREEN_FONT_WIDTH; x++) {
                const int fx = glyph_x + x;
                const bool ink = font[(glyph_y + y) * SCREEN_FONT_ROW_BYTES + fx / 8] & (0x80 >> (fx % 8));
                set_pixel(picture, column * SCREEN_FONT_WIDTH + x, top + y, ink != inverted);
            }
        }
    }
}

void screen_draw_status(const screen_status_t *status, const uint8_t *font, uint8_t *picture)
{
    char text[SCREEN_ROWS][SCREEN_COLUMNS + 12];
    memset(text, 0, sizeof(text));
    memset(picture, 0, SCREEN_BYTES);

    snprintf(text[0], sizeof(text[0]), " OpenCollar station");
    snprintf(text[1], sizeof(text[1]), "Mode  %s", status->mode);
    snprintf(text[2], sizeof(text[2]), "State %s", status->state);
    /* Frames kept in flash, and frames heard since start, on one row. */
    snprintf(text[3], sizeof(text[3]), "Saved %" PRIu32 "%s Heard %" PRIu32, status->stored, status->log_full ? " FULL" : "",
             status->heard);
    snprintf(text[4], sizeof(text[4]), "GNSS  %s", status->gnss != NULL ? status->gnss : "-");
    if (status->has_last) {
        snprintf(text[5], sizeof(text[5]), "Last  %08" PRIX32, status->last_address);
        snprintf(text[6], sizeof(text[6]), "RSSI %d SNR %d", (int)status->rssi_dbm, (int)status->snr_db);
    } else {
        snprintf(text[5], sizeof(text[5]), "Last  -");
        snprintf(text[6], sizeof(text[6]), "RSSI - SNR -");
    }
    if (status->battery_mv > 0) {
        snprintf(text[7], sizeof(text[7]), "Batt  %u.%02uV%s", status->battery_mv / 1000u, (status->battery_mv % 1000u) / 10u,
                 status->usb_power ? " USB" : "");
    } else {
        snprintf(text[7], sizeof(text[7]), "Batt  -%s", status->usb_power ? " USB" : "");
    }
    /* A station without a clock shows how long it has been on, and says it is no time. */
    const time_t seconds = (time_t)status->unix_seconds;
    struct tm utc;
    if (strcmp(status->time_source, "none") != 0 && gmtime_r(&seconds, &utc) != NULL) {
        snprintf(text[8], sizeof(text[8]), "Time  %02d:%02d UTC %s", utc.tm_hour, utc.tm_min, status->time_source);
    } else {
        snprintf(text[8], sizeof(text[8]), "Time  not set");
    }
    snprintf(text[9], sizeof(text[9]), "%s", status->eui);
    snprintf(text[10], sizeof(text[10]), "%-11.11s%-3s%5s", status->version, status->bluetooth ? "BT" : "",
             status->may_transmit ? "RX+TX" : "RX");

    for (int row = 0; row < SCREEN_ROWS; row++) {
        draw_text(picture, font, row, text[row], row == 0);
    }
}

void screen_draw_message(const char *const *lines, int count, const uint8_t *font, uint8_t *picture)
{
    memset(picture, 0, SCREEN_BYTES);
    draw_text(picture, font, 0, " OpenCollar station", true);
    for (int row = 1; row < SCREEN_ROWS; row++) {
        /* The lines start on the third row, with a row between them. */
        const int index = (row - 2) / 2;
        const bool used = row >= 2 && (row - 2) % 2 == 0 && index < count;
        draw_text(picture, font, row, used ? lines[index] : "", false);
    }
}
