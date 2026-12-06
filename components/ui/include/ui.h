/*
 * The station's own controls: the status screen on the e-paper, the two buttons and the
 * battery. Not run on a device yet.
 *
 * Button A shows the status now; held for a second and a half it switches Bluetooth on for
 * ten minutes, or off. Button B goes to the next mode: LP1 monitor, LP0 listen,
 * and in the LP0 station variant, when the station has its key and place, LP0 station.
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

/** Show a Bluetooth pairing code on the screen; 0 takes it off again. */
void ui_show_passkey(uint32_t passkey);

/** The battery voltage in millivolts, 0 when it could not be measured; and whether USB power is there. */
uint16_t ui_battery_mv(void);
bool ui_usb_power(void);

#ifdef __cplusplus
}
#endif
