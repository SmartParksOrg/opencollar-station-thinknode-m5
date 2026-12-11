/*
 * Host tests of the tracker's messages, records and LoRaWAN frames. The message
 * examples are those of the OpenCollar documentation; keys and addresses are made up.
 */

#include <stdio.h>
#include <string.h>

#include "tracker_messages.h"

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

static size_t from_hex(const char *hex, uint8_t *out)
{
    size_t count = 0;
    for (; hex[0] != '\0' && hex[1] != '\0'; hex += 2) {
        unsigned byte = 0;
        sscanf(hex, "%2x", &byte);
        out[count++] = (uint8_t)byte;
    }
    return count;
}

static bool equals_hex(const uint8_t *bytes, size_t length, const char *hex)
{
    uint8_t expected[300];
    return from_hex(hex, expected) == length && memcmp(bytes, expected, length) == 0;
}

static void test_messages(void)
{
    uint8_t message[TRACKER_MESSAGE_BYTES];
    /* The status example of the OpenCollar documentation: reset by software, 4100 mV,
       16.86 degrees, lying flat, hardware 1.4, firmware 4.4, a RangerEdge. */
    const tracker_status_t status = {
        .reset = 4, .battery_mv = 4100, .temperature_centi = 1686, .uptime_seconds = 3600,
        .acceleration_centi = {-39, -39, -1059}, .hardware_version = 0x14, .firmware_version = 0x44, .type = 0x55,
    };
    tracker_message_status(&status, message);
    CHECK(equals_hex(message, sizeof(message), "f40e0400a00095007f7f721444550000"));

    /* What does not fit its byte stays at the end of the scale. */
    const tracker_status_t extreme = {.battery_mv = 2000, .temperature_centi = 20000, .uptime_seconds = 3 * 86400,
                                      .acceleration_centi = {-20000, 0, 10000}};
    tracker_message_status(&extreme, message);
    CHECK(message[4] == 0 && message[6] == 255 && message[7] == 3);
    CHECK(message[8] == 0 && message[9] == 128 && message[10] == 255);
    const tracker_status_t full = {.battery_mv = 6000};
    tracker_message_status(&full, message);
    CHECK(message[4] == 255);

    /* The position example of the documentation: Utrecht, 21 metres. */
    tracker_message_position(1701340153, 520988075, 51251598, 21, message);
    CHECK(equals_hex(message, sizeof(message), "930ef9636865aba50d1f8e090e031500"));
    /* South and west are negative numbers. */
    tracker_message_position(1, -1, -2, 0, message);
    CHECK(equals_hex(message, sizeof(message), "930e01000000fffffffffeffffff0000"));
}

static void test_records(void)
{
    static tracker_queue_t queue;
    uint8_t message[TRACKER_MESSAGE_BYTES];
    uint8_t payload[TRACKER_PAYLOAD_MAX];
    memset(&queue, 0, sizeof(queue));

    /* The flash log example of the documentation: a position of port 13, stored 7 seconds after its fix. */
    tracker_message_position(1701339964, 520987132, 51254909, 12, message);
    CHECK(tracker_queue_add(&queue, TRACKER_PORT_POSITION, message, 1701339971));
    CHECK(tracker_records_payload(&queue, 0, 1, payload, sizeof(payload)) == TRACKER_RECORD_BYTES);
    CHECK(equals_hex(payload, TRACKER_RECORD_BYTES, "0D930E3C636865FCA10D1F7D160E030C0043636865"));

    /* Eleven records fill a frame as the collar firmware fills it. */
    CHECK(TRACKER_FRAME_RECORDS == 11);
    for (uint32_t i = 1; i < 30; i++) {
        tracker_message_position(1701340000 + i, (int32_t)i, 0, 5, message);
        CHECK(tracker_queue_add(&queue, TRACKER_PORT_POSITION, message, 1701340000 + i));
    }
    CHECK(tracker_records_payload(&queue, 0, TRACKER_FRAME_RECORDS, payload, sizeof(payload)) == 231);
    CHECK(tracker_records_payload(&queue, 0, TRACKER_FRAME_RECORDS + 1, payload, sizeof(payload)) == 0);
    CHECK(tracker_records_payload(&queue, 25, 6, payload, sizeof(payload)) == 0); /* only five are left there */
    CHECK(payload[TRACKER_RECORD_BYTES] == TRACKER_PORT_POSITION && payload[TRACKER_RECORD_BYTES + 7] == 1);

    /* Records leave from anywhere; the others keep their order. */
    tracker_queue_remove(&queue, 1, 10);
    CHECK(queue.count == 20 && queue.records[0].unix_seconds == 1701339971 && queue.records[1].unix_seconds == 1701340011);
    tracker_queue_remove(&queue, 18, 50);
    CHECK(queue.count == 18);
    tracker_queue_remove(&queue, 40, 1);
    CHECK(queue.count == 18);

    /* A full queue refuses and counts; it never overwrites. */
    while (queue.count < TRACKER_QUEUE_RECORDS) {
        CHECK(tracker_queue_add(&queue, TRACKER_PORT_STATUS, message, 5));
    }
    CHECK(!tracker_queue_add(&queue, TRACKER_PORT_STATUS, message, 6) && queue.refused == 1);
    CHECK(queue.records[0].unix_seconds == 1701339971);
}

static void test_waiting_for_a_fix(void)
{
    /* Asked at 100 s, with two minutes allowed. No fix ever: wait, then give up. */
    CHECK(tracker_fix_check(100000, 100000, false, 0, 120000) == TRACKER_FIX_WAIT);
    CHECK(tracker_fix_check(100000, 219999, false, 0, 120000) == TRACKER_FIX_WAIT);
    CHECK(tracker_fix_check(100000, 220000, false, 0, 120000) == TRACKER_FIX_NONE);
    /* The fix from before the asking does not count, however young. */
    CHECK(tracker_fix_check(100000, 103000, true, 5, 120000) == TRACKER_FIX_WAIT);
    CHECK(tracker_fix_check(100000, 103000, true, 4, 120000) == TRACKER_FIX_WAIT);
    CHECK(tracker_fix_check(100000, 230000, true, 1900, 120000) == TRACKER_FIX_NONE);
    /* A fix from after the asking is reported at once. */
    CHECK(tracker_fix_check(100000, 103000, true, 3, 120000) == TRACKER_FIX_NEW);
    CHECK(tracker_fix_check(100000, 103000, true, 0, 120000) == TRACKER_FIX_NEW);
    /* A receiver that stays awake has a fix of this very second. */
    CHECK(tracker_fix_check(100000, 100000, true, 0, 120000) == TRACKER_FIX_NEW);
    /* A new fix counts also when it comes at the last moment. */
    CHECK(tracker_fix_check(100000, 220000, true, 2, 120000) == TRACKER_FIX_NEW);
}

static void test_an_address_of_its_own(void)
{
    uint8_t address[4];
    /* Any random bytes give an address in the private range: its first byte is 0 to 3. */
    tracker_random_address((const uint8_t[]){0xFF, 0xA1, 0xB2, 0xC3}, address);
    CHECK(address[0] == 0x03 && address[1] == 0xA1 && address[2] == 0xB2 && address[3] == 0xC3);
    tracker_random_address((const uint8_t[]){0x54, 0x00, 0x00, 0x07}, address);
    CHECK(address[0] == 0x00 && address[3] == 0x07);
    /* Never the address zero. */
    tracker_random_address((const uint8_t[]){0xFC, 0x00, 0x00, 0x00}, address);
    CHECK(address[0] == 0 && address[1] == 0 && address[2] == 0 && address[3] == 1);
}

static void test_lorawan(void)
{
    /* Worked out with OpenSSL and accepted by the LoRaWAN code of Smart Parks Protect
       (shared/connectivity/adapters/lp0_station/lorawan.py), with made-up keys. */
    tracker_keys_t keys = {.address = {0x26, 0x0B, 0x1C, 0x2D}};
    for (int i = 0; i < 16; i++) {
        keys.network_key[i] = (uint8_t)i;
    }
    from_hex("F0E1D2C3B4A5968778695A4B3C2D1E0F", keys.application_key);
    uint8_t payload[TRACKER_UPLINK_MAX], frame[TRACKER_UPLINK_MAX];
    const size_t payload_bytes = from_hex("0D930E3C636865FCA10D1F7D160E030C0043636865", payload);
    const size_t length = tracker_lorawan_uplink(&keys, 0x0102, TRACKER_PORT_FLASH_LOG, payload, payload_bytes, frame);
    CHECK(length == payload_bytes + TRACKER_UPLINK_OVERHEAD);
    CHECK(equals_hex(frame, length, "402D1C0B260002011DDB578A62CC71D9C2F04E5F95F1732F72A7E92990FCC46D4615"));

    /* Another counter gives another frame; the same counter the same frame. */
    uint8_t again[TRACKER_UPLINK_MAX];
    CHECK(tracker_lorawan_uplink(&keys, 0x0102, TRACKER_PORT_FLASH_LOG, payload, payload_bytes, again) == length);
    CHECK(memcmp(frame, again, length) == 0);
    CHECK(tracker_lorawan_uplink(&keys, 0x0103, TRACKER_PORT_FLASH_LOG, payload, payload_bytes, again) == length);
    CHECK(memcmp(frame + 9, again + 9, length - 9) != 0);

    /* The largest payload gives the largest frame; nothing larger, and nothing empty. */
    memset(payload, 0x5A, sizeof(payload));
    CHECK(tracker_lorawan_uplink(&keys, 1, 29, payload, 242, frame) == 255);
    CHECK(tracker_lorawan_uplink(&keys, 1, 29, payload, 243, frame) == 0);
    CHECK(tracker_lorawan_uplink(&keys, 1, 29, payload, 0, frame) == 0);
}

int main(void)
{
    test_messages();
    test_records();
    test_waiting_for_a_fix();
    test_an_address_of_its_own();
    test_lorawan();
    printf("%d checks, %d failures\n", s_checks, s_failures);
    return s_failures == 0 ? 0 : 1;
}
