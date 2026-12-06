/*
 * Bluetooth LE as a second way to reach the station's commands: the same lines as over
 * USB serial (protocol/serial.md), over a serial-like service. Not run on a device yet.
 *
 * Bluetooth is off until it is switched on at the station, by a long press on button A or
 * by a command over the cable, and it switches itself off again. A host must pair with the
 * six-digit code the station shows on its screen; without that no command is taken.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Called with each complete line a paired host sent. The line may be changed while it is read. */
typedef void (*transfer_ble_line_t)(char *line);

/** Called when the station shows or stops showing a pairing code; 0 means no code to show. */
typedef void (*transfer_ble_passkey_t)(uint32_t passkey);

/** Keep the two callbacks. Starts nothing. */
void transfer_ble_init(transfer_ble_line_t on_line, transfer_ble_passkey_t on_passkey);

/** Switch Bluetooth on and make the station visible, for `minutes`. */
esp_err_t transfer_ble_on(uint32_t minutes);

/** Switch Bluetooth off. A host that is connected is dropped. */
void transfer_ble_off(void);

bool transfer_ble_is_on(void);

/** Send one reply line to the paired host, in pieces that fit. Nothing happens without one. */
void transfer_ble_write_line(const char *line);

/** Switches Bluetooth off when its time is over. Call about once a second. */
void transfer_ble_tick(void);

#ifdef __cplusplus
}
#endif
