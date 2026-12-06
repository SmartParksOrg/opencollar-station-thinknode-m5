/*
 * Host test of the status screen: draws it with the real font and writes it as a PBM, so a
 * person, or the test, can look at it.
 *
 * Usage: test_screen FONT_PBM OUT_PBM
 */

#include <stdio.h>
#include <string.h>

#include "screen.h"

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

static int black_pixels(const uint8_t *picture, int row)
{
    int count = 0;
    for (int y = row * SCREEN_FONT_HEIGHT; y < (row + 1) * SCREEN_FONT_HEIGHT; y++) {
        for (int x = 0; x < SCREEN_WIDTH; x++) {
            count += (picture[y * SCREEN_ROW_BYTES + x / 8] >> (7 - x % 8)) & 1;
        }
    }
    return count;
}

int main(int argc, char **argv)
{
    static const char HEADER[] = "P4\n190 90\n";
    static uint8_t file[sizeof(HEADER) - 1 + SCREEN_FONT_BYTES];
    static uint8_t picture[SCREEN_BYTES], other[SCREEN_BYTES];
    if (argc != 3) {
        return 2;
    }
    FILE *in = fopen(argv[1], "rb");
    CHECK(in != NULL && fread(file, 1, sizeof(file), in) == sizeof(file));
    if (in != NULL) {
        fclose(in);
    }
    CHECK(memcmp(file, HEADER, sizeof(HEADER) - 1) == 0);
    const uint8_t *font = file + sizeof(HEADER) - 1;

    screen_status_t status = {
        .mode = "LP0 station", .state = "receiving", .stored = 123, .heard = 4567, .has_last = true,
        .last_address = 0x0A0B0C0D, .rssi_dbm = -80, .snr_db = 9, .gnss = "fix 8 sat", .battery_mv = 3987, .usb_power = true,
        .unix_seconds = 1796208136, .time_source = "host", .eui = "012345FFFE6789AB", .version = "0.1.0-dev",
        .may_transmit = true,
    };
    screen_draw_status(&status, font, picture);
    FILE *out = fopen(argv[2], "wb");
    CHECK(out != NULL);
    if (out != NULL) {
        fprintf(out, "P4\n%d %d\n", SCREEN_WIDTH, SCREEN_HEIGHT);
        fwrite(picture, 1, sizeof(picture), out);
        fclose(out);
    }

    /* The title is white on black; every other row is mostly white with some ink. */
    CHECK(black_pixels(picture, 0) > SCREEN_WIDTH * SCREEN_FONT_HEIGHT / 2);
    for (int row = 1; row < SCREEN_ROWS; row++) {
        const int ink = black_pixels(picture, row);
        CHECK(ink > 20 && ink < SCREEN_WIDTH * SCREEN_FONT_HEIGHT / 2);
    }
    /* The two pixel rows under the last text row stay white. */
    for (int i = SCREEN_ROWS * SCREEN_FONT_HEIGHT * SCREEN_ROW_BYTES; i < SCREEN_BYTES; i++) {
        CHECK(picture[i] == 0);
    }

    /* A changed number changes its row and no other. */
    status.stored = 124;
    screen_draw_status(&status, font, other);
    for (int row = 0; row < SCREEN_ROWS; row++) {
        const size_t offset = (size_t)row * SCREEN_FONT_HEIGHT * SCREEN_ROW_BYTES;
        const int same = memcmp(picture + offset, other + offset, SCREEN_FONT_HEIGHT * SCREEN_ROW_BYTES) == 0;
        CHECK(same == (row != 3));
    }

    /* Nothing heard, no battery reading, no clock, a full log, long texts: still drawn inside the screen. */
    status = (screen_status_t){
        .mode = "a mode name that is far too long for the screen", .state = "x", .stored = 4000000000u, .log_full = true,
        .time_source = "none", .eui = "012345FFFE6789AB", .version = "a.very.long.version.string", .heard = 4000000000u,
    };
    screen_draw_status(&status, font, other);
    CHECK(black_pixels(other, 8) > 20);

    /* The pairing screen: the title, three lines with a row between them, nothing else. */
    const char *const message[] = {"Bluetooth pairing", "Type this code:", "      123 456"};
    screen_draw_message(message, 3, font, other);
    CHECK(black_pixels(other, 0) > SCREEN_WIDTH * SCREEN_FONT_HEIGHT / 2);
    CHECK(black_pixels(other, 2) > 20 && black_pixels(other, 4) > 20 && black_pixels(other, 6) > 20);
    CHECK(black_pixels(other, 1) == 0 && black_pixels(other, 3) == 0 && black_pixels(other, 8) == 0);
    /* Bluetooth switched on shows on the last row of the status and nowhere else. */
    status = (screen_status_t){.mode = "LP1 monitor", .state = "listening", .time_source = "none",
                               .eui = "012345FFFE6789AB", .version = "0.1.0-dev"};
    screen_draw_status(&status, font, picture);
    status.bluetooth = true;
    screen_draw_status(&status, font, other);
    for (int row = 0; row < SCREEN_ROWS; row++) {
        const size_t offset = (size_t)row * SCREEN_FONT_HEIGHT * SCREEN_ROW_BYTES;
        CHECK((memcmp(picture + offset, other + offset, SCREEN_FONT_HEIGHT * SCREEN_ROW_BYTES) == 0) == (row != 10));
    }

    printf("%d checks, %d failures\n", s_checks, s_failures);
    return s_failures == 0 ? 0 : 1;
}
