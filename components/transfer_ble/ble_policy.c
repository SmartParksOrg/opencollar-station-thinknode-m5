/*
 * What Bluetooth should do now, see ble_policy.h. Plain C.
 */

#include "ble_policy.h"

ble_pace_t ble_policy(const ble_state_t *state)
{
    if (state->closed) {
        return BLE_OFF;
    }
    /* The pace matters only while nobody is connected; a host keeps Bluetooth on. */
    if (state->window_open || state->host) {
        return BLE_FAST;
    }
    return state->always ? BLE_SLOW : BLE_OFF;
}
