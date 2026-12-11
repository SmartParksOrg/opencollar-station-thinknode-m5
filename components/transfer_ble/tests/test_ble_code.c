/* Host tests of the Bluetooth code gate. */

#include <stdio.h>

#include "ble_code.h"

static int s_checks;
static int s_failures;

#define CHECK(condition)                                                \
    do {                                                                \
        s_checks++;                                                     \
        if (!(condition)) {                                             \
            s_failures++;                                               \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        }                                                               \
    } while (0)

int main(void)
{
    ble_code_t gate;

    /* The code is six digits of the random number; leading zeros count. */
    ble_code_begin(&gate, 4000012345u);
    CHECK(gate.code == 12345);
    CHECK(ble_code_try(&gate, "012345") == BLE_CODE_RIGHT);
    CHECK(ble_code_try(&gate, "012345") == BLE_CODE_RIGHT);

    /* Anything else than exactly six digits is a wrong code. */
    ble_code_begin(&gate, 123456);
    CHECK(ble_code_try(&gate, "12345") == BLE_CODE_WRONG);
    CHECK(ble_code_try(&gate, "123456") == BLE_CODE_RIGHT);
    CHECK(ble_code_try(&gate, "12345a") == BLE_CODE_WRONG);

    /* The third wrong code closes the gate, also for the right code. */
    CHECK(ble_code_try(&gate, "1234567") == BLE_CODE_CLOSED);
    CHECK(ble_code_try(&gate, "123456") == BLE_CODE_CLOSED);

    /* A new code opens it again. */
    ble_code_begin(&gate, 999999);
    CHECK(ble_code_try(&gate, "") == BLE_CODE_WRONG);
    CHECK(ble_code_try(&gate, "999999") == BLE_CODE_RIGHT);

    printf("%d checks, %d failures\n", s_checks, s_failures);
    return s_failures == 0 ? 0 : 1;
}
