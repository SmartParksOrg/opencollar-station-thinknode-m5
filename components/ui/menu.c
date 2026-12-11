/*
 * The menu on the e-paper, see menu.h. Plain C.
 */

#include "menu.h"

#include <stdio.h>
#include <string.h>

const int8_t MENU_POWERS_DBM[4] = {2, 10, 14, 22};

/* What a line does when it is chosen. */
typedef enum {
    LINE_OPEN_ACTIONS,
    LINE_OPEN_GNSS,
    LINE_OPEN_SETTINGS,
    LINE_OPEN_MODE,
    LINE_OPEN_ABOUT,
    LINE_BACK,       /* to the first page */
    LINE_CANCEL_MODE, /* to the settings, with nothing changed */
    LINE_CLOSE,      /* to the status screen */
    LINE_LP1,
    LINE_LP0,
    LINE_STATION,
    LINE_TRACKER,
    LINE_BLUETOOTH,
    LINE_GNSS_POWER,
    LINE_SOUND,
    LINE_POWER,
    LINE_TRACKER_SEND,
} line_kind_t;

int8_t menu_next_power(int8_t power_dbm)
{
    for (size_t i = 0; i < sizeof(MENU_POWERS_DBM); i++) {
        if (MENU_POWERS_DBM[i] > power_dbm) {
            return MENU_POWERS_DBM[i];
        }
    }
    return MENU_POWERS_DBM[0];
}

/* The lines of the page, as kinds; the labels when `lines` is given. */
static int page_lines(const menu_t *menu, const menu_context_t *context, line_kind_t kinds[MENU_ITEMS_MAX],
                      menu_line_t *lines)
{
    static const char *const MODE_NAMES[] = {"LP1 monitor", "LP0 listen", "LP0 station", "LP0 tracker"};
    int count = 0;
    char label[MENU_LABEL_CHARS + 16];
#define LINE(kind, ...)                                                    \
    do {                                                                   \
        kinds[count] = (kind);                                             \
        if (lines != NULL) {                                               \
            snprintf(label, sizeof(label), __VA_ARGS__);                   \
            snprintf(lines[count].label, MENU_LABEL_CHARS, "%.20s", label); \
        }                                                                  \
        count++;                                                           \
    } while (0)
    /* The mode in use carries a mark. */
#define MARK(wanted) (context->mode == (wanted) ? " *" : "")

    switch (menu->page) {
    case MENU_MAIN:
        LINE(LINE_OPEN_ACTIONS, "Actions");
        LINE(LINE_OPEN_GNSS, "GNSS");
        LINE(LINE_OPEN_SETTINGS, "Settings");
        LINE(LINE_OPEN_ABOUT, "About");
        LINE(LINE_CLOSE, "Back");
        break;
    case MENU_MODE:
        LINE(LINE_LP1, "LP1 monitor%s", MARK(MENU_MODE_LP1));
        LINE(LINE_LP0, "LP0 listen%s", MARK(MENU_MODE_LP0));
        if (context->may_transmit && context->station_ready) {
            LINE(LINE_STATION, "LP0 station%s", MARK(MENU_MODE_STATION));
        }
        if (context->may_transmit && context->tracker_ready) {
            LINE(LINE_TRACKER, "LP0 tracker%s", MARK(MENU_MODE_TRACKER));
        }
        LINE(LINE_CANCEL_MODE, "Cancel");
        break;
    case MENU_ACTIONS:
        /* What can be done depends on the mode. */
        if (context->may_transmit && context->mode == MENU_MODE_TRACKER) {
            LINE(LINE_TRACKER_SEND, "Tracker: send now");
        }
        LINE(LINE_BACK, "Back");
        break;
    case MENU_SETTINGS:
        LINE(LINE_OPEN_MODE, "Mode   %s", MODE_NAMES[context->mode]);
        LINE(LINE_BLUETOOTH, "Bluetooth   %s", context->bluetooth ? "on" : "off");
        LINE(LINE_GNSS_POWER, "GNSS   %s", context->gnss_always_on ? "always on" : "saving");
        if (context->may_transmit) {
            LINE(LINE_POWER, "LP0 power %d dBm", (int)context->power_dbm);
            LINE(LINE_SOUND, "Sound       %s", context->sound ? "on" : "off");
        }
        LINE(LINE_BACK, "Back");
        break;
    default:
        break;
    }
#undef MARK
#undef LINE
    return count;
}

void menu_open(menu_t *menu)
{
    menu->page = MENU_MAIN;
    menu->cursor = 0;
}

void menu_close(menu_t *menu)
{
    menu->page = MENU_CLOSED;
    menu->cursor = 0;
}

int menu_lines(const menu_t *menu, const menu_context_t *context, const char **title, menu_line_t lines[MENU_ITEMS_MAX])
{
    static const char *const TITLES[] = {"", " Menu", " Actions", " GNSS", " Settings", " Mode", " About"};
    line_kind_t kinds[MENU_ITEMS_MAX];
    *title = TITLES[menu->page];
    return page_lines(menu, context, kinds, lines);
}

menu_action_t menu_next(menu_t *menu, const menu_context_t *context)
{
    line_kind_t kinds[MENU_ITEMS_MAX];
    if (menu->page == MENU_GNSS) {
        return MENU_REFRESH;
    }
    if (menu->page == MENU_ABOUT) {
        return MENU_NOTHING;
    }
    const int count = page_lines(menu, context, kinds, NULL);
    if (count > 0) {
        menu->cursor = (uint8_t)((menu->cursor + 1) % count);
    }
    return MENU_NOTHING;
}

/* To a page, with the cursor on its first line. */
static void go_to(menu_t *menu, menu_page_t page)
{
    menu->page = page;
    menu->cursor = 0;
}

menu_action_t menu_choose(menu_t *menu, const menu_context_t *context)
{
    line_kind_t kinds[MENU_ITEMS_MAX];
    if (menu->page == MENU_CLOSED) {
        return MENU_NOTHING;
    }
    if (menu->page == MENU_GNSS || menu->page == MENU_ABOUT) {
        /* Back to the line it was opened from. */
        menu->cursor = menu->page == MENU_GNSS ? 1 : 3;
        menu->page = MENU_MAIN;
        return MENU_NOTHING;
    }
    const int count = page_lines(menu, context, kinds, NULL);
    if (menu->cursor >= count) {
        menu->cursor = 0; /* a line went away under the cursor */
        return MENU_NOTHING;
    }
    switch (kinds[menu->cursor]) {
    case LINE_OPEN_ACTIONS:
        go_to(menu, MENU_ACTIONS);
        return MENU_NOTHING;
    case LINE_OPEN_MODE:
        go_to(menu, MENU_MODE);
        return MENU_NOTHING;
    case LINE_CANCEL_MODE:
        go_to(menu, MENU_SETTINGS);
        return MENU_NOTHING;
    case LINE_OPEN_GNSS:
        go_to(menu, MENU_GNSS);
        return MENU_NOTHING;
    case LINE_OPEN_ABOUT:
        go_to(menu, MENU_ABOUT);
        return MENU_NOTHING;
    case LINE_OPEN_SETTINGS:
        go_to(menu, MENU_SETTINGS);
        return MENU_NOTHING;
    case LINE_BACK:
        go_to(menu, MENU_MAIN);
        return MENU_NOTHING;
    case LINE_CLOSE:
        menu_close(menu);
        return MENU_NOTHING;
    /* A chosen mode shows on the status screen. */
    case LINE_LP1:
        menu_close(menu);
        return MENU_SET_LP1;
    case LINE_LP0:
        menu_close(menu);
        return MENU_SET_LP0;
    case LINE_STATION:
        menu_close(menu);
        return MENU_SET_STATION;
    case LINE_TRACKER:
        menu_close(menu);
        return MENU_SET_TRACKER;
    case LINE_BLUETOOTH:
        /* Bluetooth that goes on puts its code on the screen. */
        menu_close(menu);
        return MENU_TOGGLE_BLUETOOTH;
    /* A setting changes in place: the page stays, with the new value. */
    case LINE_GNSS_POWER:
        return MENU_TOGGLE_GNSS;
    case LINE_POWER:
        return MENU_NEXT_POWER;
    case LINE_SOUND:
        return MENU_TOGGLE_SOUND;
    case LINE_TRACKER_SEND:
        menu_close(menu);
        return MENU_TRACKER_SEND;
    }
    return MENU_NOTHING;
}
