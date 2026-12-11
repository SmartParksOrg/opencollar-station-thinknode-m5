/*
 * The menu on the e-paper: what is on each page, where the cursor is, and what a button
 * does. Button B held opens it; in it button A goes to the next line and button B chooses.
 *
 * C library only: it draws nothing and changes nothing itself. The host tests walk through it.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MENU_ITEMS_MAX   6
#define MENU_LABEL_CHARS 21 /* a row of the screen and its end */

typedef enum {
    MENU_CLOSED,   /**< the status screen */
    MENU_MAIN,
    MENU_ACTIONS,  /**< what can be done now */
    MENU_GNSS,     /**< the GNSS screen: no list */
    MENU_SETTINGS,
    MENU_MODE,     /**< a setting with a page of its own, under Settings */
    MENU_ABOUT,    /**< whose station this is and which firmware it runs: no list */
} menu_page_t;

typedef enum {
    MENU_MODE_LP1,
    MENU_MODE_LP0,
    MENU_MODE_STATION,
    MENU_MODE_TRACKER,
} menu_mode_t;

/** What the station is and is set to, for the lines the menu offers. */
typedef struct {
    menu_mode_t mode;
    bool may_transmit;    /**< the LP0 station variant: it has transmit power and maybe more modes */
    bool station_ready;   /**< the station mode can be chosen: key and place are set */
    bool tracker_ready;   /**< the tracker mode can be chosen: the cluster key is set */
    bool bluetooth;
    bool gnss_always_on;
    bool sound;           /**< the buzzer sounds for stored frames */
    int8_t power_dbm;
} menu_context_t;

/** What the caller must do after a press. The menu has already moved. */
typedef enum {
    MENU_NOTHING,          /**< nothing but showing the menu as it now is */
    MENU_SET_LP1,
    MENU_SET_LP0,
    MENU_SET_STATION,
    MENU_SET_TRACKER,
    MENU_TOGGLE_BLUETOOTH,
    MENU_TOGGLE_GNSS,      /**< between always on and saving power */
    MENU_TOGGLE_SOUND,
    MENU_NEXT_POWER,       /**< the next transmit power of MENU_POWERS_DBM */
    MENU_TRACKER_SEND,
    MENU_REFRESH,          /**< draw the page again: the GNSS screen with new values */
} menu_action_t;

typedef struct {
    menu_page_t page;
    uint8_t cursor;
} menu_t;

/** One line of a page. */
typedef struct {
    char label[MENU_LABEL_CHARS];
} menu_line_t;

/** The transmit powers the menu steps through, in dBm. */
extern const int8_t MENU_POWERS_DBM[4];

/** The power after `power_dbm` in MENU_POWERS_DBM: the next higher one, or the lowest after the highest. */
int8_t menu_next_power(int8_t power_dbm);

/** Open the menu at its first page. */
void menu_open(menu_t *menu);

/** Back to the status screen. */
void menu_close(menu_t *menu);

/** The page's title, and its lines into `lines`. Returns the number of lines, 0 for the GNSS and About screens. */
int menu_lines(const menu_t *menu, const menu_context_t *context, const char **title, menu_line_t lines[MENU_ITEMS_MAX]);

/** Button A: the next line, and after the last one the first. On the GNSS screen: draw it again. On the About screen: nothing. */
menu_action_t menu_next(menu_t *menu, const menu_context_t *context);

/** Button B: choose the line under the cursor. */
menu_action_t menu_choose(menu_t *menu, const menu_context_t *context);

#ifdef __cplusplus
}
#endif
