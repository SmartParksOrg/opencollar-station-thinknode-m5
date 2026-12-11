/*
 * The tracker's messages, records and LoRaWAN frames, see tracker_messages.h. Plain C.
 */

#include "tracker_messages.h"

#include <string.h>

#include "lp0_port.h"

#define MESSAGE_STATUS   0xF4
#define MESSAGE_POSITION 0x93
#define MESSAGE_DATA     (TRACKER_MESSAGE_BYTES - 2)

/* A value between -100 and +100, in hundredths, on the firmware's scale of 0 to 255. */
static uint8_t scaled(int16_t centi)
{
    const int32_t limited = centi < -10000 ? -10000 : centi > 10000 ? 10000 : centi;
    return (uint8_t)(((limited + 10000) * 255 + 10000) / 20000);
}

void tracker_message_status(const tracker_status_t *status, uint8_t out[TRACKER_MESSAGE_BYTES])
{
    const uint32_t battery = status->battery_mv < 2500 ? 0 : (status->battery_mv - 2500u) / 10u;
    const uint32_t days = status->uptime_seconds / 86400u;
    out[0] = MESSAGE_STATUS;
    out[1] = MESSAGE_DATA;
    out[2] = status->reset;
    out[3] = status->errors;
    out[4] = (uint8_t)(battery > 255 ? 255 : battery);
    out[5] = 0; /* no message waiting, no PIN, no join error, no LR11xx satellites */
    out[6] = scaled(status->temperature_centi);
    out[7] = (uint8_t)days;
    out[8] = scaled(status->acceleration_centi[0]);
    out[9] = scaled(status->acceleration_centi[1]);
    out[10] = scaled(status->acceleration_centi[2]);
    out[11] = status->hardware_version;
    out[12] = status->firmware_version;
    out[13] = status->type;
    out[14] = 0; /* the charging voltage: not measured */
    out[15] = 0; /* no satellite modem, no fence */
}

void tracker_message_position(uint32_t fix_unix_seconds, int32_t latitude_e7, int32_t longitude_e7,
                              uint16_t accuracy_m, uint8_t out[TRACKER_MESSAGE_BYTES])
{
    out[0] = MESSAGE_POSITION;
    out[1] = MESSAGE_DATA;
    sys_put_le32(fix_unix_seconds, out + 2);
    sys_put_le32((uint32_t)latitude_e7, out + 6);
    sys_put_le32((uint32_t)longitude_e7, out + 10);
    sys_put_le16(accuracy_m, out + 14);
}

tracker_fix_t tracker_fix_check(int64_t asked_ms, int64_t now_ms, bool has_fix, int64_t fix_age_seconds,
                                int64_t allowed_ms)
{
    /* The age comes in whole seconds, rounded down: a fix of the same second counts. */
    if (has_fix && fix_age_seconds >= 0 && fix_age_seconds * 1000 <= now_ms - asked_ms) {
        return TRACKER_FIX_NEW;
    }
    return now_ms - asked_ms >= allowed_ms ? TRACKER_FIX_NONE : TRACKER_FIX_WAIT;
}

bool tracker_queue_add(tracker_queue_t *queue, uint8_t port, const uint8_t message[TRACKER_MESSAGE_BYTES],
                       uint32_t unix_seconds)
{
    if (queue->count >= TRACKER_QUEUE_RECORDS) {
        queue->refused++;
        return false;
    }
    tracker_record_t *record = &queue->records[queue->count++];
    record->port = port;
    memcpy(record->message, message, TRACKER_MESSAGE_BYTES);
    record->unix_seconds = unix_seconds;
    return true;
}

void tracker_queue_remove(tracker_queue_t *queue, size_t first, size_t count)
{
    if (first >= queue->count) {
        return;
    }
    if (count > queue->count - first) {
        count = queue->count - first;
    }
    memmove(&queue->records[first], &queue->records[first + count],
            (queue->count - first - count) * sizeof(queue->records[0]));
    queue->count -= count;
}

size_t tracker_records_payload(const tracker_queue_t *queue, size_t first, size_t count, uint8_t *out, size_t capacity)
{
    if (first > queue->count || count > queue->count - first || count * TRACKER_RECORD_BYTES > capacity) {
        return 0;
    }
    size_t offset = 0;
    for (size_t i = 0; i < count; i++) {
        const tracker_record_t *record = &queue->records[first + i];
        out[offset++] = record->port;
        memcpy(out + offset, record->message, TRACKER_MESSAGE_BYTES);
        offset += TRACKER_MESSAGE_BYTES;
        sys_put_le32(record->unix_seconds, out + offset);
        offset += 4;
    }
    return offset;
}

void tracker_random_address(const uint8_t random[4], uint8_t address[4])
{
    /* The top seven bits of an address are the network's id: 0 and 1 are for anyone's own use. */
    address[0] = random[0] & 0x03;
    address[1] = random[1];
    address[2] = random[2];
    address[3] = random[3];
    if ((address[0] | address[1] | address[2] | address[3]) == 0) {
        address[3] = 1;
    }
}

/* The block LoRaWAN 1.0 starts its encryption stream and its MIC with: a first byte, the
   direction (0 for an uplink), the address and the counter low byte first, and a last byte. */
static void lorawan_block(uint8_t first, const tracker_keys_t *keys, uint16_t counter, uint8_t last, uint8_t block[16])
{
    memset(block, 0, 16);
    block[0] = first;
    for (int i = 0; i < 4; i++) {
        block[6 + i] = keys->address[3 - i];
    }
    sys_put_le16(counter, block + 10);
    block[15] = last;
}

size_t tracker_lorawan_uplink(const tracker_keys_t *keys, uint16_t counter, uint8_t port, const uint8_t *payload,
                              size_t payload_bytes, uint8_t out[TRACKER_UPLINK_MAX])
{
    if (payload_bytes == 0 || payload_bytes > TRACKER_UPLINK_MAX - TRACKER_UPLINK_OVERHEAD) {
        return 0;
    }
    out[0] = 0x40; /* unconfirmed data up */
    for (int i = 0; i < 4; i++) {
        out[1 + i] = keys->address[3 - i];
    }
    out[5] = 0; /* no options */
    sys_put_le16(counter, out + 6);
    out[8] = port;
    /* The payload is XORed with a stream of encrypted counter blocks, numbered from 1. */
    for (size_t offset = 0; offset < payload_bytes; offset += 16) {
        uint8_t block[16], stream[16];
        lorawan_block(0x01, keys, counter, (uint8_t)(offset / 16 + 1), block);
        if (lp0_port_aes128_encrypt(keys->application_key, block, stream) != 0) {
            return 0;
        }
        for (size_t i = 0; i < 16 && offset + i < payload_bytes; i++) {
            out[9 + offset + i] = payload[offset + i] ^ stream[i];
        }
    }
    /* The MIC: the first four bytes of the CMAC over a block of its own and the frame. */
    const size_t signed_bytes = 9 + payload_bytes;
    uint8_t block[16], tag[16];
    lorawan_block(0x49, keys, counter, (uint8_t)signed_bytes, block);
    const struct lp0_port_part parts[] = {{block, sizeof(block)}, {out, signed_bytes}};
    if (lp0_port_cmac(keys->network_key, parts, 2, tag) != 0) {
        return 0;
    }
    memcpy(out + signed_bytes, tag, 4);
    return signed_bytes + 4;
}
