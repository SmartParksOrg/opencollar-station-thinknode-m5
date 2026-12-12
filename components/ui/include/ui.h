/*
 * The station's own controls: the status screen on the e-paper, the two buttons and the
 * battery.
 *
 * Button A lights the screen and shows the status when it is out of date; held for a second
 * and a half it switches Bluetooth on for ten minutes, or off. Button B held opens the menu
 * (menu.h): actions and settings, the mode among them. In the menu button A goes to the next
 * line and button B chooses it. A short press on button B outside the menu goes to the next
 * screen (screen.h): the status, the offload screen in LP0 station and LP0 tracker mode, the
 * GNSS screen, and the identity screen, which also shows for a while at start. It never changes a mode.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Start the buttons, the battery measurement and the task that keeps the screen. */
esp_err_t ui_start(void);

/** Tell the screen about a frame that was heard: its sender's address and how well it came in. */
void ui_note_frame(uint32_t address, int16_t rssi_dbm, int8_t snr_db);

/** Show the code a Bluetooth host must give, in place of the status, or take it off again. */
void ui_show_code(bool show, uint32_t code);

/**
 * Sound: with it on, the buzzer gives one short sound for every frame the LP0 station stores,
 * for a station that lies around or sits in a pocket. Off unless someone switches it on; the
 * choice is kept across a restart. Call ui_set_sound() after the default NVS partition is ready.
 */
bool ui_sound(void);
esp_err_t ui_set_sound(bool on);

/** Tell the UI that the LP0 station stored a frame: it sounds, when sound is on. */
void ui_note_stored(void);

/** One short sound now, whatever the setting: to hear what the buzzer does. */
void ui_beep(void);

/** The battery voltage in millivolts, 0 when it could not be measured; and whether USB power is there. */
uint16_t ui_battery_mv(void);
bool ui_usb_power(void);

#ifdef __cplusplus
}
#endif
