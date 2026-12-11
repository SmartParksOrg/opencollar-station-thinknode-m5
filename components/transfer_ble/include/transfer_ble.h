/*
 * Bluetooth LE as a second way to reach the station's commands: the same lines as over
 * USB serial (protocol/serial.md), over a serial-like service.
 *
 * Bluetooth is off until it is switched on at the station, by a long press on button A or
 * by a command over the cable, and it switches itself off again. There is no pairing and
 * the link is not encrypted (docs/decisions.md, D87). A host must give the four-digit code
 * the station shows on its screen; until then the station takes no command from it.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Called with each complete line a host sent. The line may be changed while it is read.
 * Ask transfer_ble_unlocked() whether the host may give commands yet.
 */
typedef void (*transfer_ble_line_t)(char *line);

/** Called when the screen must show the code a host has to give, or stop showing it. */
typedef void (*transfer_ble_code_t)(bool show, uint32_t code);

/** Keep the two callbacks. Starts nothing. */
void transfer_ble_init(transfer_ble_line_t on_line, transfer_ble_code_t on_code);

/** Switch Bluetooth on and make the station visible, for `minutes`, with a new code. */
esp_err_t transfer_ble_on(uint32_t minutes);

/** Switch Bluetooth off. A host that is connected is dropped. */
void transfer_ble_off(void);

bool transfer_ble_is_on(void);

/** True when the connected host has given the code. */
bool transfer_ble_unlocked(void);

/**
 * Check the code a host gave, as text. The third wrong code since Bluetooth was switched
 * on switches it off. Returns true when the host may now give commands.
 */
bool transfer_ble_try_code(const char *digits);

/** Send one reply line to the connected host, in pieces that fit. Nothing happens without one. */
void transfer_ble_write_line(const char *line);

/** Switches Bluetooth off when its time is over. Call about once a second. */
void transfer_ble_tick(void);

#ifdef __cplusplus
}
#endif
