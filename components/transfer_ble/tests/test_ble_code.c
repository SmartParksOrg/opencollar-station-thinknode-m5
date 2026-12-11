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

    /* The code is four digits of the random number; leading zeros count. */
    ble_code_begin(&gate, 4000120345u);
    CHECK(gate.code == 345);
    CHECK(ble_code_try(&gate, "0345") == BLE_CODE_RIGHT);
    CHECK(ble_code_try(&gate, "0345") == BLE_CODE_RIGHT);

    /* Anything else than exactly four digits is a wrong code. */
    ble_code_begin(&gate, 1234);
    CHECK(ble_code_try(&gate, "123") == BLE_CODE_WRONG);
    CHECK(ble_code_try(&gate, "1234") == BLE_CODE_RIGHT);
    CHECK(ble_code_try(&gate, "123a") == BLE_CODE_WRONG);

    /* The third wrong code closes the gate, also for the right code. */
    CHECK(ble_code_try(&gate, "12345") == BLE_CODE_CLOSED);
    CHECK(ble_code_try(&gate, "1234") == BLE_CODE_CLOSED);

    /* A new code opens it again. */
    ble_code_begin(&gate, 9999);
    CHECK(ble_code_try(&gate, "") == BLE_CODE_WRONG);
    CHECK(ble_code_try(&gate, "9999") == BLE_CODE_RIGHT);

    printf("%d checks, %d failures\n", s_checks, s_failures);
    return s_failures == 0 ? 0 : 1;
}
