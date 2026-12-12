/*
 * Draws the screens of the device as PBM pictures, with the firmware's own screen code and
 * font, for the pictures in docs/device-guide.md. Every value shown is made up.
 *
 * Usage: draw_screens FONT_PBM LOGO_PBM OUT_DIR
 */

#include <stdio.h>
#include <string.h>

#include "menu.h"
#include "screen.h"

static const uint8_t *s_font;
static const char *s_folder;
static uint8_t s_picture[SCREEN_BYTES];

static int save(const char *name)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.pbm", s_folder, name);
    FILE *out = fopen(path, "wb");
    if (out == NULL) {
        return 1;
    }
    fprintf(out, "P4\n%d %d\n", SCREEN_WIDTH, SCREEN_HEIGHT);
    fwrite(s_picture, 1, sizeof(s_picture), out);
    return fclose(out) == 0 ? 0 : 1;
}

/* A page of the menu as the device draws it. */
static int save_menu(const char *name, menu_page_t page, int cursor, const menu_context_t *context)
{
    const menu_t menu = {.page = page, .cursor = (uint8_t)cursor};
    menu_line_t lines[MENU_ITEMS_MAX];
    const char *labels[MENU_ITEMS_MAX];
    const char *title;
    const int count = menu_lines(&menu, context, &title, lines);
    for (int i = 0; i < count; i++) {
        labels[i] = lines[i].label;
    }
    screen_draw_menu(title, labels, count, cursor, s_font, s_picture);
    return save(name);
}

int main(int argc, char **argv)
{
    static const char FONT_HEADER[] = "P4\n190 90\n";
    static const char LOGO_HEADER[] = "P4\n100 100\n";
    static uint8_t font[sizeof(FONT_HEADER) - 1 + SCREEN_FONT_BYTES];
    static uint8_t logo[sizeof(LOGO_HEADER) - 1 + SCREEN_LOGO_BYTES];
    if (argc != 4) {
        return 2;
    }
    FILE *in = fopen(argv[1], "rb");
    if (in == NULL || fread(font, 1, sizeof(font), in) != sizeof(font)) {
        return 1;
    }
    fclose(in);
    in = fopen(argv[2], "rb");
    if (in == NULL || fread(logo, 1, sizeof(logo), in) != sizeof(logo)) {
        return 1;
    }
    fclose(in);
    s_font = font + sizeof(FONT_HEADER) - 1;
    s_folder = argv[3];
    int failed = 0;

    const screen_status_t status = {
        .mode = "LP0 station", .state = "receiving", .stored = 42, .heard = 57, .has_last = true,
        .last_address = 0x0A0B0C0D, .rssi_dbm = -80, .snr_db = 9, .gnss = "fix 8 sat", .battery_mv = 3987, .usb_power = false,
        .unix_seconds = 1796208136, .time_source = "gnss", .eui = "012345FFFE6789AB", .version = "0.1.0-dev",
        .may_transmit = true,
    };
    screen_draw_status(&status, s_font, s_picture);
    failed += save("status");

    const menu_context_t context = {
        .mode = MENU_MODE_STATION, .may_transmit = true, .station_ready = true, .tracker_ready = true, .power_dbm = 14,
    };
    failed += save_menu("menu", MENU_MAIN, 0, &context);
    failed += save_menu("settings", MENU_SETTINGS, 0, &context);
    failed += save_menu("mode", MENU_MODE, 2, &context);
    menu_context_t tracker = context;
    tracker.mode = MENU_MODE_TRACKER;
    failed += save_menu("actions", MENU_ACTIONS, 0, &tracker);

    const screen_gnss_t gnss = {
        .state = "fix", .satellites = 8, .accuracy_m = 4, .has_position = true, .latitude_e7 = 520907000,
        .longitude_e7 = 51214000, .fix_age_seconds = 12, .unix_seconds = 1796208136, .time_source = "gnss",
        .has_search = true, .search_seconds = 9, .search_hot = true,
    };
    screen_draw_gnss(&gnss, s_font, s_picture);
    failed += save("gnss");

    screen_draw_about(logo + sizeof(LOGO_HEADER) - 1, "0.1.0-dev", s_font, s_picture);
    failed += save("about");

    screen_draw_code("0345", s_font, s_picture);
    failed += save("code");

    const screen_offload_t waiting = {
        .tracker = true, .number = 12, .has_last = true, .last_end = "complete", .last_age_seconds = 130,
        .confirmed = 30, .next_seconds = 48,
    };
    screen_draw_offload(&waiting, s_font, s_picture);
    failed += save("offload-tracker");
    const screen_offload_t stored = {
        .number = 42, .has_last = true, .last_end = "complete", .last_age_seconds = 130, .last_frames = 3,
        .last_address = 0x0A0B0C0D, .visits = 12,
    };
    screen_draw_offload(&stored, s_font, s_picture);
    failed += save("offload-station");

    const screen_log_t reports = {
        .tracker = true, .number = 148, .full_percent = 5, .has_newest = true, .newest_age_seconds = 190,
        .status = 37, .status_confirmed = 34, .positions = 111, .positions_confirmed = 87, .waiting = 27,
    };
    screen_draw_log(&reports, s_font, s_picture);
    failed += save("log-tracker");
    const screen_log_t frames = {
        .number = 64, .full_percent = 3, .has_newest = true, .newest_age_seconds = 190, .trackers = 2, .not_taken = 64,
    };
    screen_draw_log(&frames, s_font, s_picture);
    failed += save("log-station");

    const screen_identity_t tracker_identity = {
        .mode = "LP0 tracker", .tracker = true, .address = 0x0A0B0C0D, .eui = "012345FFFE6789AB", .version = "0.1.0-dev",
    };
    screen_draw_identity(&tracker_identity, s_font, s_picture);
    failed += save("identity-tracker");
    const screen_identity_t station_identity = {.mode = "LP0 station", .eui = "012345FFFE6789AB", .version = "0.1.0-dev"};
    screen_draw_identity(&station_identity, s_font, s_picture);
    failed += save("identity-station");
    return failed == 0 ? 0 : 1;
}
