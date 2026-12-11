/*
 * The code a host must give before the station takes its commands over Bluetooth
 * (docs/decisions.md, D87 and D96): four digits that the station shows on its screen while
 * Bluetooth is on. Three wrong codes close the gate until Bluetooth is switched on again.
 *
 * C library only, so the host tests build this file.
 */

#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BLE_CODE_DIGITS 4
#define BLE_CODE_TRIES  3

typedef struct {
    uint32_t code;
    uint8_t wrong; /**< wrong codes given since ble_code_begin() */
} ble_code_t;

typedef enum {
    BLE_CODE_RIGHT,
    BLE_CODE_WRONG,
    BLE_CODE_CLOSED, /**< too many wrong codes: nothing is accepted any more */
} ble_code_result_t;

/** A new code, from a random number, and no wrong tries. */
void ble_code_begin(ble_code_t *gate, uint32_t random);

/** Check what a host gave: exactly four digits. A wrong one counts, a right one does not reset the count. */
ble_code_result_t ble_code_try(ble_code_t *gate, const char *digits);

#ifdef __cplusplus
}
#endif
