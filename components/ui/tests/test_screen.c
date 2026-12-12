/*
 * Host test of the status screen: draws it with the real font and writes it as a PBM, so a
 * person, or the test, can look at it.
 *
 * Usage: test_screen FONT_PBM OUT_PBM
 */

#include <stdio.h>
#include <string.h>

#include "menu.h"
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

static bool same_row(const uint8_t *a, const uint8_t *b, int row)
{
    const size_t offset = (size_t)row * SCREEN_FONT_HEIGHT * SCREEN_ROW_BYTES;
    return memcmp(a + offset, b + offset, SCREEN_FONT_HEIGHT * SCREEN_ROW_BYTES) == 0;
}

/* The label of a line of the page the menu is on. */
static const char *label(const menu_t *menu, const menu_context_t *context, int line)
{
    static menu_line_t lines[MENU_ITEMS_MAX];
    const char *title;
    return line < menu_lines(menu, context, &title, lines) ? lines[line].label : "";
}

static int line_count(const menu_t *menu, const menu_context_t *context)
{
    menu_line_t lines[MENU_ITEMS_MAX];
    const char *title;
    return menu_lines(menu, context, &title, lines);
}

/* Walk through the menu as a person would, with the two buttons. */
static void test_menu(void)
{
    menu_t menu = {.page = MENU_CLOSED};
    menu_context_t context = {.mode = MENU_MODE_LP1};
    const char *title;
    menu_line_t lines[MENU_ITEMS_MAX];

    /* A press on the status screen chooses nothing. */
    CHECK(menu_choose(&menu, &context) == MENU_NOTHING && menu.page == MENU_CLOSED);

    menu_open(&menu);
    CHECK(menu.page == MENU_MAIN && menu.cursor == 0);
    CHECK(menu_lines(&menu, &context, &title, lines) == 4 && strcmp(title, " Menu") == 0);
    CHECK(strcmp(lines[0].label, "Actions") == 0 && strcmp(lines[1].label, "Settings") == 0);
    CHECK(strcmp(lines[2].label, "About") == 0 && strcmp(lines[3].label, "Back") == 0);
    /* Button A goes down the lines and from the last to the first. */
    for (int i = 1; i <= 4; i++) {
        CHECK(menu_next(&menu, &context) == MENU_NOTHING && menu.cursor == i % 4);
    }
    /* About is a screen without lines: button A changes nothing, button B goes back to its line. */
    menu.cursor = 2;
    CHECK(menu_choose(&menu, &context) == MENU_NOTHING && menu.page == MENU_ABOUT);
    CHECK(menu_lines(&menu, &context, &title, lines) == 0 && strcmp(title, " About") == 0);
    CHECK(menu_next(&menu, &context) == MENU_NOTHING && menu.page == MENU_ABOUT);
    CHECK(menu_choose(&menu, &context) == MENU_NOTHING && menu.page == MENU_MAIN && menu.cursor == 2);
    /* Back leaves the menu. */
    menu.cursor = 3;
    CHECK(menu_choose(&menu, &context) == MENU_NOTHING && menu.page == MENU_CLOSED);

    /* Settings: the mode first, with the one in use, then the values that change in place. */
    menu_open(&menu);
    menu.cursor = 1;
    CHECK(menu_choose(&menu, &context) == MENU_NOTHING && menu.page == MENU_SETTINGS && menu.cursor == 0);
    CHECK(menu_lines(&menu, &context, &title, lines) == 4 && strcmp(title, " Settings") == 0);
    CHECK(strcmp(lines[0].label, "Mode   LP1 monitor") == 0 && strcmp(lines[1].label, "Bluetooth   off") == 0);
    CHECK(strcmp(lines[2].label, "GNSS   saving") == 0 && strcmp(lines[3].label, "Back") == 0);

    /* The mode has a page of its own. The receive-only firmware offers its two modes and Cancel. */
    CHECK(menu_choose(&menu, &context) == MENU_NOTHING && menu.page == MENU_MODE && menu.cursor == 0);
    CHECK(menu_lines(&menu, &context, &title, lines) == 3 && strcmp(title, " Mode") == 0);
    CHECK(strcmp(label(&menu, &context, 0), "LP1 monitor *") == 0 && strcmp(label(&menu, &context, 1), "LP0 listen") == 0);
    CHECK(strcmp(label(&menu, &context, 2), "Cancel") == 0);
    /* Cancel changes nothing and goes back to the settings. */
    menu.cursor = 2;
    CHECK(menu_choose(&menu, &context) == MENU_NOTHING && menu.page == MENU_SETTINGS && menu.cursor == 0);
    /* A chosen mode closes the menu: the status screen shows it. */
    CHECK(menu_choose(&menu, &context) == MENU_NOTHING && menu.page == MENU_MODE);
    CHECK(menu_next(&menu, &context) == MENU_NOTHING);
    CHECK(menu_choose(&menu, &context) == MENU_SET_LP0 && menu.page == MENU_CLOSED);

    /* The station variant offers a mode once it is set up for it. */
    context = (menu_context_t){.mode = MENU_MODE_STATION, .may_transmit = true, .station_ready = true, .power_dbm = 14};
    menu.page = MENU_MODE;
    menu.cursor = 0;
    CHECK(line_count(&menu, &context) == 4 && strcmp(label(&menu, &context, 2), "LP0 station *") == 0);
    context.tracker_ready = true;
    CHECK(line_count(&menu, &context) == 5 && strcmp(label(&menu, &context, 3), "LP0 tracker") == 0);
    menu.cursor = 3;
    CHECK(menu_choose(&menu, &context) == MENU_SET_TRACKER && menu.page == MENU_CLOSED);
    menu.page = MENU_MODE;
    menu.cursor = 2;
    CHECK(menu_choose(&menu, &context) == MENU_SET_STATION);
    menu.page = MENU_MODE;
    menu.cursor = 0;
    CHECK(menu_choose(&menu, &context) == MENU_SET_LP1);

    /* Its settings also hold the transmit power. A value changes in place, and the page shows it. */
    menu.page = MENU_SETTINGS;
    CHECK(line_count(&menu, &context) == 6);
    CHECK(strcmp(label(&menu, &context, 0), "Mode   LP0 station") == 0);
    CHECK(strcmp(label(&menu, &context, 3), "LP0 power 14 dBm") == 0 && strcmp(label(&menu, &context, 4), "Sound       off") == 0);
    CHECK(strcmp(label(&menu, &context, 5), "Back") == 0);
    /* Sound is switched in place, like the other values. */
    menu.cursor = 4;
    CHECK(menu_choose(&menu, &context) == MENU_TOGGLE_SOUND && menu.page == MENU_SETTINGS && menu.cursor == 4);
    context.sound = true;
    CHECK(strcmp(label(&menu, &context, 4), "Sound       on") == 0);
    menu.cursor = 2;
    CHECK(menu_choose(&menu, &context) == MENU_TOGGLE_GNSS && menu.page == MENU_SETTINGS && menu.cursor == 2);
    context.gnss_always_on = true;
    CHECK(strcmp(label(&menu, &context, 2), "GNSS   always on") == 0);
    menu.cursor = 3;
    CHECK(menu_choose(&menu, &context) == MENU_NEXT_POWER && menu.page == MENU_SETTINGS);
    /* Bluetooth that goes on shows its code: the menu makes room. */
    menu.cursor = 1;
    CHECK(menu_choose(&menu, &context) == MENU_TOGGLE_BLUETOOTH && menu.page == MENU_CLOSED);
    context.bluetooth = true;
    menu.page = MENU_SETTINGS;
    CHECK(strcmp(label(&menu, &context, 1), "Bluetooth   on") == 0);
    /* Bluetooth that is always on says so; choosing the line switches it off. */
    context.bluetooth_always = true;
    CHECK(strcmp(label(&menu, &context, 1), "Bluetooth   always") == 0);
    context.bluetooth = false;
    CHECK(strcmp(label(&menu, &context, 1), "Bluetooth   off") == 0);
    context.bluetooth = true;
    context.bluetooth_always = false;
    menu.cursor = 5;
    CHECK(menu_choose(&menu, &context) == MENU_NOTHING && menu.page == MENU_MAIN);

    menu_open(&menu);

    /* Actions: what can be done now. A station has none; a tracker can send at once. */
    menu.cursor = 0;
    CHECK(menu_choose(&menu, &context) == MENU_NOTHING && menu.page == MENU_ACTIONS);
    CHECK(menu_lines(&menu, &context, &title, lines) == 1 && strcmp(title, " Actions") == 0);
    CHECK(strcmp(lines[0].label, "Back") == 0);
    context.mode = MENU_MODE_TRACKER;
    CHECK(line_count(&menu, &context) == 2 && strcmp(label(&menu, &context, 0), "Tracker: send now") == 0);
    CHECK(menu_choose(&menu, &context) == MENU_TRACKER_SEND && menu.page == MENU_CLOSED);
    /* A cursor on a line that went away chooses nothing, and goes to the first line. */
    menu.page = MENU_ACTIONS;
    menu.cursor = 1;
    context.mode = MENU_MODE_STATION;
    CHECK(menu_choose(&menu, &context) == MENU_NOTHING && menu.page == MENU_ACTIONS && menu.cursor == 0);
    CHECK(menu_choose(&menu, &context) == MENU_NOTHING && menu.page == MENU_MAIN);

    /* The powers go up in steps and start again at the lowest. */
    CHECK(menu_next_power(-9) == 2 && menu_next_power(2) == 10 && menu_next_power(12) == 14);
    CHECK(menu_next_power(14) == 22 && menu_next_power(22) == 2);
}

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

    /* The log screen of a tracker: title, what the number is, the number over three rows, four lines, the buttons. */
    screen_log_t log = {
        .tracker = true, .number = 148, .full_percent = 5, .has_newest = true, .newest_age_seconds = 190,
        .status = 37, .status_confirmed = 34, .positions = 111, .positions_confirmed = 87, .waiting = 27,
    };
    screen_draw_log(&log, font, other);
    CHECK(black_pixels(other, 0) > SCREEN_WIDTH * SCREEN_FONT_HEIGHT / 2);
    CHECK(black_pixels(other, 1) > 20 && black_pixels(other, 10) > 20);
    for (int row = 2; row < 9; row++) {
        CHECK(black_pixels(other, row) > 20);
    }
    CHECK(black_pixels(other, 9) == 0);
    /* More positions confirmed changes the percentage on their line and nothing else. */
    log.positions_confirmed = 111;
    screen_draw_log(&log, font, picture);
    for (int row = 0; row < SCREEN_ROWS; row++) {
        CHECK(same_row(picture, other, row) == (row != 6));
    }
    /* A kind without reports has no percentage. */
    log.status = 0;
    log.status_confirmed = 0;
    screen_draw_log(&log, font, other);
    CHECK(black_pixels(other, 5) > 20 && black_pixels(other, 5) < black_pixels(picture, 5));
    /* A station has four lines. More trackers than it tells apart show on the first. */
    log = (screen_log_t){.number = 64, .full_percent = 3, .trackers = 32, .not_taken = 64};
    screen_draw_log(&log, font, other);
    CHECK(black_pixels(other, 5) > 20 && black_pixels(other, 8) > 20 && black_pixels(other, 9) == 0);
    log.more_trackers = true;
    screen_draw_log(&log, font, picture);
    for (int row = 0; row < SCREEN_ROWS; row++) {
        CHECK(same_row(picture, other, row) == (row != 5));
    }
    /* Numbers too long for the screen stay inside it. */
    log = (screen_log_t){.tracker = true, .number = 4000000000u, .full_percent = 4000000000u, .has_newest = true,
                         .newest_age_seconds = 4000000000ll, .status = 4000000000u, .status_confirmed = 4000000000u,
                         .positions = 4000000000u, .positions_confirmed = 5, .waiting = 4000000000u};
    screen_draw_log(&log, font, other);
    for (int i = SCREEN_ROWS * SCREEN_FONT_HEIGHT * SCREEN_ROW_BYTES; i < SCREEN_BYTES; i++) {
        CHECK(other[i] == 0);
    }

    /* The offload screen of a tracker: title, what the number is, the number over four rows, three lines, the buttons. */
    screen_offload_t offload = {
        .tracker = true, .number = 12, .has_last = true, .last_end = "complete", .last_age_seconds = 130,
        .confirmed = 30, .next_seconds = 48,
    };
    screen_draw_offload(&offload, font, other);
    CHECK(black_pixels(other, 0) > SCREEN_WIDTH * SCREEN_FONT_HEIGHT / 2);
    CHECK(black_pixels(other, 1) > 20 && black_pixels(other, 10) > 20);
    CHECK(black_pixels(other, 6) > 20 && black_pixels(other, 7) > 20 && black_pixels(other, 8) > 20);
    CHECK(black_pixels(other, 9) == 0);
    int number_ink = 0;
    for (int row = 2; row < 6; row++) {
        number_ink += black_pixels(other, row);
    }
    CHECK(number_ink > 16 * 2 * 30);
    /* Another number waiting changes the large digits and nothing else. */
    offload.number = 65;
    screen_draw_offload(&offload, font, picture);
    for (int row = 0; row < SCREEN_ROWS; row++) {
        CHECK(same_row(picture, other, row) == (row < 2 || row > 5));
    }
    /* Nothing waiting and no visit yet: there is no next visit to name. */
    offload = (screen_offload_t){.tracker = true};
    screen_draw_offload(&offload, font, other);
    CHECK(!same_row(picture, other, 7) && !same_row(picture, other, 8));
    /* A station has four lines; without a visit only the first and the last of them. */
    offload = (screen_offload_t){
        .number = 55, .has_last = true, .last_end = "complete", .last_age_seconds = 7300, .last_frames = 3,
        .last_address = 0x0356FF24, .visits = 12,
    };
    screen_draw_offload(&offload, font, picture);
    for (int row = 6; row < 10; row++) {
        CHECK(black_pixels(picture, row) > 20);
    }
    offload.has_last = false;
    screen_draw_offload(&offload, font, other);
    CHECK(black_pixels(other, 6) > 20 && black_pixels(other, 7) == 0 && black_pixels(other, 8) == 0 && black_pixels(other, 9) > 20);
    /* A number too long for the screen, and a long word, stay inside it. */
    offload = (screen_offload_t){.number = 4000000000u, .has_last = true, .last_end = "a word that is far too long", .visits = 4000000000u};
    screen_draw_offload(&offload, font, other);
    for (int y = 2 * SCREEN_FONT_HEIGHT; y < 6 * SCREEN_FONT_HEIGHT; y++) {
        CHECK(other[y * SCREEN_ROW_BYTES + SCREEN_ROW_BYTES] == other[(y + 1) * SCREEN_ROW_BYTES]);
    }
    for (int i = SCREEN_ROWS * SCREEN_FONT_HEIGHT * SCREEN_ROW_BYTES; i < SCREEN_BYTES; i++) {
        CHECK(other[i] == 0);
    }

    /* The identity screen of a tracker: its address twice as large over two rows, its EUI and the firmware below. */
    screen_identity_t identity = {.mode = "LP0 tracker", .tracker = true, .address = 0x0356FF24, .eui = "012345FFFE6789AB", .version = "0.1.0-dev"};
    screen_draw_identity(&identity, font, other);
    CHECK(black_pixels(other, 0) > SCREEN_WIDTH * SCREEN_FONT_HEIGHT / 2);
    CHECK(black_pixels(other, 1) > 20 && black_pixels(other, 2) == 0);
    CHECK(black_pixels(other, 3) + black_pixels(other, 4) > 4 * 8 * 30);
    CHECK(black_pixels(other, 5) == 0 && black_pixels(other, 6) == 0);
    CHECK(black_pixels(other, 7) > 20 && black_pixels(other, 8) > 20 && black_pixels(other, 10) > 20);
    /* Another address is another picture, in the rows of the address only. */
    identity.address = 0xA9C81B60;
    screen_draw_identity(&identity, font, picture);
    for (int row = 0; row < SCREEN_ROWS; row++) {
        CHECK(same_row(picture, other, row) == (row != 3 && row != 4));
    }
    /* Every other mode shows the station EUI, in two halves over four rows, inside a margin. */
    identity = (screen_identity_t){.mode = "LP0 station", .eui = "012345FFFE6789AB", .version = "0.1.0-dev"};
    screen_draw_identity(&identity, font, picture);
    CHECK(black_pixels(picture, 3) + black_pixels(picture, 4) > 4 * 8 * 30);
    CHECK(black_pixels(picture, 5) + black_pixels(picture, 6) > 4 * 8 * 30);
    CHECK(black_pixels(picture, 7) == 0 && black_pixels(picture, 8) > 20);
    for (int y = 3 * SCREEN_FONT_HEIGHT; y < 7 * SCREEN_FONT_HEIGHT; y++) {
        CHECK(picture[y * SCREEN_ROW_BYTES] == 0 && picture[y * SCREEN_ROW_BYTES + 1] == 0);
        CHECK(picture[y * SCREEN_ROW_BYTES + SCREEN_ROW_BYTES - 1] == 0 && picture[y * SCREEN_ROW_BYTES + SCREEN_ROW_BYTES - 2] == 0);
    }
    /* An EUI that is too long or too short is drawn as far as it goes, inside the screen. */
    identity.eui = "012345FFFE6789ABCDEF0123";
    screen_draw_identity(&identity, font, other);
    for (int row = 0; row < SCREEN_ROWS; row++) {
        CHECK(same_row(picture, other, row));
    }
    identity.eui = "0123";
    screen_draw_identity(&identity, font, other);
    CHECK(black_pixels(other, 5) == 0 && black_pixels(other, 6) == 0);

    /* The code screen: the title, a line, the four digits over four rows, and what to do with them. */
    screen_draw_code("0345", font, other);
    CHECK(black_pixels(other, 0) > SCREEN_WIDTH * SCREEN_FONT_HEIGHT / 2);
    CHECK(black_pixels(other, 2) > 20 && black_pixels(other, 9) > 20 && black_pixels(other, 10) > 20);
    CHECK(black_pixels(other, 1) == 0 && black_pixels(other, 3) == 0 && black_pixels(other, 8) == 0);
    /* Each digit is sixteen times the ink of a small one, and the four stand inside a margin. */
    int large = 0;
    for (int row = 4; row < 8; row++) {
        large += black_pixels(other, row);
    }
    CHECK(large > 16 * 4 * 30);
    for (int y = 4 * SCREEN_FONT_HEIGHT; y < 8 * SCREEN_FONT_HEIGHT; y++) {
        CHECK(other[y * SCREEN_ROW_BYTES] == 0 && other[y * SCREEN_ROW_BYTES + 1] == 0);
        CHECK(other[y * SCREEN_ROW_BYTES + SCREEN_ROW_BYTES - 1] == 0 && other[y * SCREEN_ROW_BYTES + SCREEN_ROW_BYTES - 2] == 0);
    }
    /* Another code is another picture, in those rows only. */
    screen_draw_code("0346", font, picture);
    for (int row = 0; row < SCREEN_ROWS; row++) {
        CHECK(same_row(picture, other, row) == (row < 4 || row > 7));
    }
    /* Text that is no code draws no digits and stays inside the screen. */
    screen_draw_code("12345678", font, picture);
    screen_draw_code("ab", font, picture);
    CHECK(black_pixels(picture, 5) == 0);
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

    /* A page of the menu: the title and the line under the cursor are white on black. */
    const char *const menu_page[] = {"LP1 monitor *", "LP0 listen", "Cancel"};
    screen_draw_menu(" Mode", menu_page, 3, 1, font, picture);
    CHECK(black_pixels(picture, 0) > SCREEN_WIDTH * SCREEN_FONT_HEIGHT / 2);
    CHECK(black_pixels(picture, 1) == 0 && black_pixels(picture, 5) == 0);
    CHECK(black_pixels(picture, 2) > 20 && black_pixels(picture, 2) < SCREEN_WIDTH * SCREEN_FONT_HEIGHT / 2);
    CHECK(black_pixels(picture, 3) > SCREEN_WIDTH * SCREEN_FONT_HEIGHT / 2);
    CHECK(black_pixels(picture, 4) > 20 && black_pixels(picture, 10) > 20);
    /* The cursor on another line changes those two rows only. */
    screen_draw_menu(" Mode", menu_page, 3, 2, font, other);
    for (int row = 0; row < SCREEN_ROWS; row++) {
        CHECK(same_row(picture, other, row) == (row != 3 && row != 4));
    }

    /* The GNSS screen, with a fix in the south and the west, and without one. */
    screen_gnss_t gnss = {
        .state = "fix", .satellites = 8, .accuracy_m = 4, .has_position = true, .latitude_e7 = -338688000,
        .longitude_e7 = -1512093000, .fix_age_seconds = 12, .unix_seconds = 1796208136, .time_source = "gnss",
    };
    screen_draw_gnss(&gnss, font, picture);
    CHECK(black_pixels(picture, 0) > SCREEN_WIDTH * SCREEN_FONT_HEIGHT / 2);
    for (int row = 1; row < SCREEN_ROWS; row++) {
        CHECK(black_pixels(picture, row) > 20);
    }
    /* How long the last search took changes its row and no other. */
    gnss.has_search = true;
    gnss.search_seconds = 9;
    gnss.search_hot = true;
    screen_draw_gnss(&gnss, font, other);
    for (int row = 0; row < SCREEN_ROWS; row++) {
        CHECK(same_row(picture, other, row) == (row != 9));
    }
    gnss.has_search = false;
    gnss.fix_age_seconds = 5400;
    screen_draw_gnss(&gnss, font, other);
    for (int row = 0; row < SCREEN_ROWS; row++) {
        CHECK(same_row(picture, other, row) == (row != 6));
    }
    gnss = (screen_gnss_t){.state = "searching", .time_source = "none", .always_on = true};
    screen_draw_gnss(&gnss, font, other);
    CHECK(!same_row(picture, other, 4) && !same_row(picture, other, 7) && !same_row(picture, other, 8));

    /* The About screen: the logo in the top half, in the middle, and three lines of text under it. */
    static uint8_t logo[SCREEN_LOGO_BYTES];
    memset(logo, 0xFF, sizeof(logo)); /* a black square stands in for the logo */
    screen_draw_about(logo, "0.1.0-dev", font, picture);
    for (int y = 0; y < SCREEN_HEIGHT; y++) {
        for (int x = 0; x < SCREEN_WIDTH; x++) {
            const int black = (picture[y * SCREEN_ROW_BYTES + x / 8] >> (7 - x % 8)) & 1;
            if (y < SCREEN_LOGO_HEIGHT) {
                CHECK(black == (x >= 50 && x < 150)); /* every pixel of the logo, and nothing beside it */
            }
        }
    }
    CHECK(black_pixels(picture, 6) > 20 && black_pixels(picture, 7) > 20 && black_pixels(picture, 8) > 20);
    CHECK(black_pixels(picture, 9) == 0 && black_pixels(picture, 10) > 5);
    /* The text stands in the middle: as much white left of it as right of it, within a character. */
    for (int row = 6; row <= 8; row++) {
        int first = SCREEN_WIDTH, last = 0;
        for (int y = row * SCREEN_FONT_HEIGHT; y < (row + 1) * SCREEN_FONT_HEIGHT; y++) {
            for (int x = 0; x < SCREEN_WIDTH; x++) {
                if ((picture[y * SCREEN_ROW_BYTES + x / 8] >> (7 - x % 8)) & 1) {
                    first = x < first ? x : first;
                    last = x > last ? x : last;
                }
            }
        }
        CHECK(first - (SCREEN_WIDTH - 1 - last) <= SCREEN_FONT_WIDTH && (SCREEN_WIDTH - 1 - last) - first <= SCREEN_FONT_WIDTH);
    }
    /* Another version changes its row only. */
    screen_draw_about(logo, "1.2.3", font, other);
    for (int row = 0; row < SCREEN_ROWS; row++) {
        CHECK(same_row(picture, other, row) == (row != 7));
    }
    /* A version too long for the row stays inside the screen. */
    screen_draw_about(logo, "a.very.long.version.string.indeed", font, other);

    test_menu();

    printf("%d checks, %d failures\n", s_checks, s_failures);
    return s_failures == 0 ? 0 : 1;
}
