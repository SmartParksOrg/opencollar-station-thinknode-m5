/*
 * The station's own controls: the status screen on the e-paper, the two buttons and the
 * battery.
 *
 * Button A lights the screen and shows the status when it is out of date; held for a second
 * and a half it switches Bluetooth on for ten minutes, or off. Button B held opens the menu
 * (menu.h): actions, a GNSS screen and settings, the mode among them. In the menu button A goes to the next
 * line and button B chooses it. A short press on button B outside the menu does nothing, so
 * that a mode is not changed by accident.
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

/** The battery voltage in millivolts, 0 when it could not be measured; and whether USB power is there. */
uint16_t ui_battery_mv(void);
bool ui_usb_power(void);

#ifdef __cplusplus
}
#endif
