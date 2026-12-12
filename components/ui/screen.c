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

/* One character, each of its pixels drawn as a square of `scale` pixels, with its top left corner at x, y. */
static void draw_large(uint8_t *picture, const uint8_t *font, int x, int y, int scale, char c)
{
    const int glyph = c - ' ';
    const int glyph_x = (glyph % SCREEN_FONT_PER_ROW) * SCREEN_FONT_WIDTH;
    const int glyph_y = (glyph / SCREEN_FONT_PER_ROW) * SCREEN_FONT_HEIGHT;
    for (int row = 0; row < SCREEN_FONT_HEIGHT * scale; row++) {
        for (int column = 0; column < SCREEN_FONT_WIDTH * scale; column++) {
            const int fx = glyph_x + column / scale;
            if (font[(glyph_y + row / scale) * SCREEN_FONT_ROW_BYTES + fx / 8] & (0x80 >> (fx % 8))) {
                set_pixel(picture, x + column, y + row, true);
            }
        }
    }
}

void screen_draw_code(const char *digits, const uint8_t *font, uint8_t *picture)
{
    enum { SCALE = 4, TOP_ROW = 4 };
    memset(picture, 0, SCREEN_BYTES);
    draw_text(picture, font, 0, " OpenCollar station", true);
    draw_text(picture, font, 2, "  Bluetooth is on", false);
    /* The digits four times as large, in the middle of the screen. */
    int count = 0;
    while (count < SCREEN_CODE_DIGITS_MAX && digits[count] >= '0' && digits[count] <= '9') {
        count++;
    }
    const int left = (SCREEN_WIDTH - count * SCREEN_FONT_WIDTH * SCALE) / 2;
    for (int i = 0; i < count; i++) {
        draw_large(picture, font, left + i * SCREEN_FONT_WIDTH * SCALE, TOP_ROW * SCREEN_FONT_HEIGHT, SCALE, digits[i]);
    }
    draw_text(picture, font, 9, " Type this code on", false);
    draw_text(picture, font, 10, " the Manage page", false);
}

static void draw_centred(uint8_t *picture, const uint8_t *font, int row, const char *text);

/* A time span in the largest unit that keeps it short: "45s", "12m", "3h", "2d". */
static void format_age(char *out, size_t size, int64_t seconds)
{
    const long long age = seconds < 0 ? 0 : (long long)seconds;
    if (age < 120) {
        snprintf(out, size, "%llds", age);
    } else if (age < 7200) {
        snprintf(out, size, "%lldm", age / 60);
    } else if (age < 172800) {
        snprintf(out, size, "%lldh", age / 3600);
    } else {
        snprintf(out, size, "%lldd", age / 86400);
    }
}

void screen_draw_offload(const screen_offload_t *offload, const uint8_t *font, uint8_t *picture)
{
    enum { SCALE = 4, NUMBER_ROW = 2, DETAIL_ROW = 6 };
    char text[4][SCREEN_COLUMNS + 24];
    char digits[12], age[24] = "";
    memset(text, 0, sizeof(text));
    memset(picture, 0, SCREEN_BYTES);

    draw_text(picture, font, 0, offload->tracker ? " LP0 tracker" : " LP0 station", true);
    draw_text(picture, font, 1, offload->tracker ? " Waiting to offload" : "   Frames stored", false);
    /* The number four times as large, in the middle. More digits than fit show as the most that do. */
    snprintf(digits, sizeof(digits), "%" PRIu32, offload->number);
    if (strlen(digits) > SCREEN_CODE_DIGITS_MAX) {
        snprintf(digits, sizeof(digits), "99999");
    }
    const int count = (int)strlen(digits);
    const int left = (SCREEN_WIDTH - count * SCREEN_FONT_WIDTH * SCALE) / 2;
    for (int i = 0; i < count; i++) {
        draw_large(picture, font, left + i * SCREEN_FONT_WIDTH * SCALE, NUMBER_ROW * SCREEN_FONT_HEIGHT, SCALE, digits[i]);
    }

    if (offload->has_last) {
        format_age(age, sizeof(age), offload->last_age_seconds);
    }
    if (offload->tracker) {
        snprintf(text[0], sizeof(text[0]), "Confirmed %" PRIu32, offload->confirmed);
        if (offload->has_last) {
            snprintf(text[1], sizeof(text[1]), "Last  %s %s", offload->last_end, age);
        } else {
            snprintf(text[1], sizeof(text[1]), "Last  no visit yet");
        }
        if (offload->next_seconds > 0) {
            snprintf(text[2], sizeof(text[2]), "Next  in %" PRIu32 " s", offload->next_seconds);
        } else {
            snprintf(text[2], sizeof(text[2]), "Next  %s", offload->number > 0 ? "now" : "-");
        }
    } else if (offload->has_last) {
        snprintf(text[0], sizeof(text[0]), "Last  %" PRIu32 " frame%s %s", offload->last_frames,
                 offload->last_frames == 1 ? "" : "s", age);
        snprintf(text[1], sizeof(text[1]), "From  %08" PRIX32, offload->last_address);
        snprintf(text[2], sizeof(text[2]), "Ended %s", offload->last_end);
        snprintf(text[3], sizeof(text[3]), "Visits %" PRIu32, offload->visits);
    } else {
        snprintf(text[0], sizeof(text[0]), "Last  no visit yet");
        snprintf(text[3], sizeof(text[3]), "Visits %" PRIu32, offload->visits);
    }
    for (int i = 0; i < 4; i++) {
        draw_text(picture, font, DETAIL_ROW + i, text[i], false);
    }
    draw_text(picture, font, SCREEN_ROWS - 1, "> again       O next", false);
}

/* A kind of report on the log screen: how many there are, and which part of them a station confirmed. */
static void format_kind(char *out, size_t size, const char *name, uint32_t count, uint32_t confirmed)
{
    if (count == 0) {
        snprintf(out, size, "%-9s%5u", name, 0u);
        return;
    }
    const uint32_t part = confirmed >= count ? 100 : (uint32_t)((uint64_t)confirmed * 100 / count);
    snprintf(out, size, "%-9s%5" PRIu32 " %3" PRIu32 " %%", name, count, part);
}

void screen_draw_log(const screen_log_t *log, const uint8_t *font, uint8_t *picture)
{
    enum { SCALE = 3, NUMBER_ROW = 2, DETAIL_ROW = 5, DETAILS = 5 };
    char text[DETAILS][SCREEN_COLUMNS + 24];
    char digits[12], age[24] = "";
    memset(text, 0, sizeof(text));
    memset(picture, 0, SCREEN_BYTES);

    draw_text(picture, font, 0, " Log", true);
    draw_text(picture, font, 1, log->tracker ? "  Reports in flash" : "  Frames in flash", false);
    /* More digits than fit show as the most that do. */
    snprintf(digits, sizeof(digits), "%" PRIu32, log->number);
    if (strlen(digits) > SCREEN_CODE_DIGITS_MAX) {
        snprintf(digits, sizeof(digits), "99999");
    }
    const int count = (int)strlen(digits);
    const int left = (SCREEN_WIDTH - count * SCREEN_FONT_WIDTH * SCALE) / 2;
    for (int i = 0; i < count; i++) {
        draw_large(picture, font, left + i * SCREEN_FONT_WIDTH * SCALE, NUMBER_ROW * SCREEN_FONT_HEIGHT, SCALE, digits[i]);
    }

    const uint32_t full = log->full_percent > 100 ? 100 : log->full_percent;
    if (log->has_newest) {
        format_age(age, sizeof(age), log->newest_age_seconds);
    }
    if (log->tracker) {
        format_kind(text[0], sizeof(text[0]), "Status", log->status, log->status_confirmed);
        format_kind(text[1], sizeof(text[1]), "Position", log->positions, log->positions_confirmed);
        snprintf(text[2], sizeof(text[2]), "Waiting  %5" PRIu32, log->waiting);
        if (log->has_newest) {
            snprintf(text[3], sizeof(text[3]), "Full %" PRIu32 " %%  new %s", full, age);
        } else {
            snprintf(text[3], sizeof(text[3]), "Full %" PRIu32 " %%", full);
        }
    } else {
        snprintf(text[0], sizeof(text[0]), "Trackers   %" PRIu32 "%s", log->trackers, log->more_trackers ? "+" : "");
        snprintf(text[1], sizeof(text[1]), "Not taken  %" PRIu32, log->not_taken);
        snprintf(text[2], sizeof(text[2]), "Full       %" PRIu32 " %%", full);
        if (log->has_newest) {
            snprintf(text[3], sizeof(text[3]), "Newest     %s ago", age);
        } else {
            snprintf(text[3], sizeof(text[3]), "Newest     -");
        }
    }
    for (int i = 0; i < DETAILS; i++) {
        draw_text(picture, font, DETAIL_ROW + i, text[i], false);
    }
    draw_text(picture, font, SCREEN_ROWS - 1, "> again       O next", false);
}

/* Text at `scale` times its size, in the middle of the screen, with its top at text row `row`. */
static void draw_large_centred(uint8_t *picture, const uint8_t *font, int row, int scale, const char *text, int count)
{
    const int left = (SCREEN_WIDTH - count * SCREEN_FONT_WIDTH * scale) / 2;
    for (int i = 0; i < count; i++) {
        const char c = text[i] >= ' ' && text[i] <= '~' ? text[i] : '?';
        draw_large(picture, font, left + i * SCREEN_FONT_WIDTH * scale, row * SCREEN_FONT_HEIGHT, scale, c);
    }
}

void screen_draw_identity(const screen_identity_t *identity, const uint8_t *font, uint8_t *picture)
{
    enum { SCALE = 2, HALF = 8, FIRST_ROW = 3 };
    char text[SCREEN_COLUMNS + 24];
    memset(picture, 0, SCREEN_BYTES);
    snprintf(text, sizeof(text), " %s", identity->mode);
    draw_text(picture, font, 0, text, true);
    const int eui_length = (int)strnlen(identity->eui, 2 * HALF);
    if (identity->tracker) {
        draw_centred(picture, font, 1, "Device address");
        snprintf(text, sizeof(text), "%08" PRIX32, identity->address);
        draw_large_centred(picture, font, FIRST_ROW, SCALE, text, HALF);
        snprintf(text, sizeof(text), "EUI %.16s", identity->eui);
        draw_text(picture, font, 7, text, false);
    } else {
        /* Sixteen digits do not fit on one row at this size: two rows of eight. */
        draw_centred(picture, font, 1, "Station EUI");
        draw_large_centred(picture, font, FIRST_ROW, SCALE, identity->eui, eui_length < HALF ? eui_length : HALF);
        if (eui_length > HALF) {
            draw_large_centred(picture, font, FIRST_ROW + SCALE, SCALE, identity->eui + HALF, eui_length - HALF);
        }
    }
    snprintf(text, sizeof(text), "Firmware %s", identity->version);
    draw_text(picture, font, 8, text, false);
    draw_text(picture, font, SCREEN_ROWS - 1, "              O next", false);
}

void screen_draw_menu(const char *title, const char *const *lines, int count, int cursor, const uint8_t *font,
                      uint8_t *picture)
{
    memset(picture, 0, SCREEN_BYTES);
    draw_text(picture, font, 0, title, true);
    for (int row = 1; row < SCREEN_ROWS - 1; row++) {
        const int index = row - 2;
        char text[SCREEN_COLUMNS + 4] = "";
        if (index >= 0 && index < count) {
            snprintf(text, sizeof(text), " %.19s", lines[index]);
        }
        draw_text(picture, font, row, text, index >= 0 && index < count && index == cursor);
    }
    draw_text(picture, font, SCREEN_ROWS - 1, "> next      O choose", false);
}

/* Degrees with seven decimals, from degrees times ten million. */
static void format_degrees(char *out, size_t size, const char *label, int32_t e7)
{
    const int64_t value = e7 < 0 ? -(int64_t)e7 : e7;
    snprintf(out, size, "%s%s%lld.%07lld", label, e7 < 0 ? "-" : "", (long long)(value / 10000000), (long long)(value % 10000000));
}

void screen_draw_gnss(const screen_gnss_t *gnss, const uint8_t *font, uint8_t *picture)
{
    char text[SCREEN_ROWS][SCREEN_COLUMNS + 24];
    memset(text, 0, sizeof(text));
    memset(picture, 0, SCREEN_BYTES);

    snprintf(text[0], sizeof(text[0]), " GNSS");
    snprintf(text[1], sizeof(text[1]), "State %s", gnss->state);
    snprintf(text[2], sizeof(text[2]), "Sats  %u", (unsigned)gnss->satellites);
    if (gnss->accuracy_m > 0) {
        snprintf(text[3], sizeof(text[3]), "Acc   %u m", (unsigned)gnss->accuracy_m);
    } else {
        snprintf(text[3], sizeof(text[3]), "Acc   -");
    }
    if (gnss->has_position) {
        format_degrees(text[4], sizeof(text[4]), "Lat   ", gnss->latitude_e7);
        format_degrees(text[5], sizeof(text[5]), "Lon   ", gnss->longitude_e7);
        /* The age in the largest unit that keeps it short. */
        const long long age = (long long)gnss->fix_age_seconds;
        if (age < 120) {
            snprintf(text[6], sizeof(text[6]), "Fix   %lld s ago", age);
        } else if (age < 7200) {
            snprintf(text[6], sizeof(text[6]), "Fix   %lld min ago", age / 60);
        } else {
            snprintf(text[6], sizeof(text[6]), "Fix   %lld h ago", age / 3600);
        }
    } else {
        snprintf(text[4], sizeof(text[4]), "Lat   -");
        snprintf(text[5], sizeof(text[5]), "Lon   -");
        snprintf(text[6], sizeof(text[6]), "Fix   none yet");
    }
    const time_t seconds = (time_t)gnss->unix_seconds;
    struct tm utc;
    if (strcmp(gnss->time_source, "none") != 0 && gmtime_r(&seconds, &utc) != NULL) {
        snprintf(text[7], sizeof(text[7]), "Time  %02d:%02d:%02d %s", utc.tm_hour, utc.tm_min, utc.tm_sec, gnss->time_source);
    } else {
        snprintf(text[7], sizeof(text[7]), "Time  not set");
    }
    snprintf(text[8], sizeof(text[8]), "Power %s", gnss->always_on ? "always on" : "saving");
    /* How long the last search took, to see whether fixes after a sleep are quick. */
    if (gnss->has_search) {
        snprintf(text[9], sizeof(text[9]), "Took  %" PRIu32 " s %s", gnss->search_seconds, gnss->search_hot ? "hot" : "cold");
    } else {
        snprintf(text[9], sizeof(text[9]), "Took  -");
    }
    snprintf(text[10], sizeof(text[10]), "> again       O next");

    for (int row = 0; row < SCREEN_ROWS; row++) {
        draw_text(picture, font, row, text[row], row == 0);
    }
}

/* A row of text in the middle of the screen. */
static void draw_centred(uint8_t *picture, const uint8_t *font, int row, const char *text)
{
    char padded[SCREEN_COLUMNS + 1];
    const int length = (int)strnlen(text, SCREEN_COLUMNS);
    snprintf(padded, sizeof(padded), "%*s%.*s", (SCREEN_COLUMNS - length) / 2, "", length, text);
    draw_text(picture, font, row, padded, false);
}

void screen_draw_about(const uint8_t *logo, const char *version, const uint8_t *font, uint8_t *picture)
{
    char text[SCREEN_COLUMNS + 24];
    memset(picture, 0, SCREEN_BYTES);
    /* The logo as it is, pixel for pixel, at the top in the middle. */
    const int left = (SCREEN_WIDTH - SCREEN_LOGO_WIDTH) / 2;
    for (int y = 0; y < SCREEN_LOGO_HEIGHT; y++) {
        for (int x = 0; x < SCREEN_LOGO_WIDTH; x++) {
            if (logo[y * SCREEN_LOGO_ROW_BYTES + x / 8] & (0x80 >> (x % 8))) {
                set_pixel(picture, left + x, y, true);
            }
        }
    }
    draw_centred(picture, font, 6, "OpenCollar station");
    snprintf(text, sizeof(text), "Firmware %s", version);
    draw_centred(picture, font, 7, text);
    draw_centred(picture, font, 8, "www.smartparks.org");
    draw_text(picture, font, SCREEN_ROWS - 1, "              O back", false);
}
