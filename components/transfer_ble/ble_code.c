/*
 * The code a host must give over Bluetooth, see ble_code.h.
 */

#include "ble_code.h"

#include <stdbool.h>
#include <string.h>

void ble_code_begin(ble_code_t *gate, uint32_t random)
{
    gate->code = random % 1000000;
    gate->wrong = 0;
}

ble_code_result_t ble_code_try(ble_code_t *gate, const char *digits)
{
    if (gate->wrong >= BLE_CODE_TRIES) {
        return BLE_CODE_CLOSED;
    }
    uint32_t given = 0;
    bool well_formed = strlen(digits) == BLE_CODE_DIGITS;
    for (int i = 0; well_formed && i < BLE_CODE_DIGITS; i++) {
        well_formed = digits[i] >= '0' && digits[i] <= '9';
        given = given * 10 + (uint32_t)(digits[i] - '0');
    }
    if (well_formed && given == gate->code) {
        return BLE_CODE_RIGHT;
    }
    gate->wrong++;
    return gate->wrong >= BLE_CODE_TRIES ? BLE_CODE_CLOSED : BLE_CODE_WRONG;
}
