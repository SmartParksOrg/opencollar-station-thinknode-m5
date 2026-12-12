/*
 * Host test of the Bluetooth policy: when it is on, and how often it shows itself.
 */

#include <assert.h>
#include <stdio.h>

#include "ble_policy.h"

static ble_pace_t pace(bool always, bool window_open, bool host, bool closed)
{
    const ble_state_t state = {.always = always, .window_open = window_open, .host = host, .closed = closed};
    return ble_policy(&state);
}

int main(void)
{
    /* Switched on by hand: easy to find for its minutes, then off, unless a host is at work. */
    assert(pace(false, true, false, false) == BLE_FAST);
    assert(pace(false, false, false, false) == BLE_OFF);
    assert(pace(false, false, true, false) == BLE_FAST);
    /* Always on: slow when nobody asked for it, fast in the minutes after a press. */
    assert(pace(true, false, false, false) == BLE_SLOW);
    assert(pace(true, true, false, false) == BLE_FAST);
    assert(pace(true, false, true, false) == BLE_FAST);
    /* Too many wrong codes switch it off, whatever the setting. */
    assert(pace(true, true, true, true) == BLE_OFF);
    assert(pace(false, true, false, true) == BLE_OFF);
    printf("ble policy: ok\n");
    return 0;
}
