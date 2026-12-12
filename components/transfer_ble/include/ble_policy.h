/*
 * What Bluetooth should do now, from its settings and its state (docs/decisions.md, D118):
 * stay as it is, be easy to find, be found slowly to spare the battery, or go off.
 *
 * C library only, so the host tests build this file.
 */

#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool always;      /**< the setting: Bluetooth stays on without a press */
    bool window_open; /**< the minutes since it was switched on by hand are not over */
    bool host;        /**< a host is connected and may give commands */
    bool closed;      /**< too many wrong codes */
} ble_state_t;

typedef enum {
    BLE_OFF,
    BLE_FAST, /**< visible often: a host finds the station at once */
    BLE_SLOW, /**< visible about once a second: found within some seconds, for little power */
} ble_pace_t;

/** What Bluetooth that is on should be now. */
ble_pace_t ble_policy(const ble_state_t *state);

#ifdef __cplusplus
}
#endif
