/*
 * Bluetooth LE as a second way to reach the station's commands: the same lines as over
 * USB serial (protocol/serial.md), over a serial-like service.
 *
 * Bluetooth is off until it is switched on at the station, by a long press on button A or
 * by a command over the cable, and it switches itself off again. There is no pairing and
 * the link is not encrypted (docs/decisions.md, D87). A host must give the four-digit code
 * the station shows on its screen; until then the station takes no command from it.
 *
 * Two settings change that, for a station in a remote place (D118). With "always" Bluetooth
 * is on from the start and stays on; while nobody asked for it the station shows itself
 * about once a second, to spare the battery. With the code switched off any host that
 * connects may give commands. Both are kept across a restart, and neither is set at first.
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

/** Keep the two callbacks and read the settings. Starts nothing. Call after the default NVS partition is ready. */
void transfer_ble_init(transfer_ble_line_t on_line, transfer_ble_code_t on_code);

/** Switch Bluetooth on when its setting says always. Call once, after transfer_ble_init(). */
esp_err_t transfer_ble_start(void);

/** Whether Bluetooth is on from the start and stays on. Setting it switches Bluetooth on. */
bool transfer_ble_always(void);
esp_err_t transfer_ble_set_always(bool always);

/** Whether a host must give the code on the screen. */
bool transfer_ble_code_needed(void);
esp_err_t transfer_ble_set_code_needed(bool needed);

/**
 * Switch Bluetooth on and make the station easy to find, for `minutes`, with a new code.
 * After that it goes off, or with the always setting shows itself slowly again.
 */
esp_err_t transfer_ble_on(uint32_t minutes);

/** Switch Bluetooth off, until it is switched on again or the station restarts. A host that is connected is dropped. */
void transfer_ble_off(void);

bool transfer_ble_is_on(void);

/** True in the minutes after Bluetooth was switched on by hand: the station is easy to find and shows its code. */
bool transfer_ble_is_open(void);

/** End those minutes now: Bluetooth goes off, or with the always setting shows itself slowly again. */
void transfer_ble_rest(void);

/** True when the connected host has given the code. */
bool transfer_ble_unlocked(void);

/**
 * Check the code a host gave, as text. The third wrong code since Bluetooth was switched
 * on switches it off. Returns true when the host may now give commands.
 */
bool transfer_ble_try_code(const char *digits);

/** Send one reply line to the connected host, in pieces that fit. Nothing happens without one. */
void transfer_ble_write_line(const char *line);

/** Switches Bluetooth off, or to showing itself slowly, when its time is over. Call about once a second. */
void transfer_ble_tick(void);

#ifdef __cplusplus
}
#endif
