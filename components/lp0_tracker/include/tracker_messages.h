/*
 * What the LP0 tracker offloads: OpenCollar messages as a collar makes them, kept as
 * records, and packed into LoRaWAN uplinks on port 29 as a collar packs its flash log.
 *
 * The formats are those of the OpenCollar Edge firmware: a status message on port 4, a short
 * position on port 13, a stored record as port, message and time, and an offloaded frame as
 * an unconfirmed LoRaWAN 1.0 uplink whose payload is a row of records.
 *
 * C library only, and the AES of the LP0 port: the host tests run it.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TRACKER_PORT_STATUS    4
#define TRACKER_PORT_POSITION  13
#define TRACKER_PORT_FLASH_LOG 29
#define TRACKER_MESSAGE_BYTES  16  /* both messages: id, length and 14 bytes */
#define TRACKER_RECORD_BYTES   (1 + TRACKER_MESSAGE_BYTES + 4)
#define TRACKER_QUEUE_RECORDS  120
/* A LoRaWAN uplink: header, address, control, counter, port, payload and a MIC of four bytes. */
#define TRACKER_UPLINK_OVERHEAD 13
#define TRACKER_UPLINK_MAX      255
/* The most records the collar firmware puts in one offloaded frame: its payload is at most 233 bytes. */
#define TRACKER_PAYLOAD_MAX     233
#define TRACKER_FRAME_RECORDS   (TRACKER_PAYLOAD_MAX / TRACKER_RECORD_BYTES)

/** What a status message says. Values the M5 cannot measure are sent as a collar sends "nothing". */
typedef struct {
    uint8_t reset;            /**< why the device last started; 0 for power on */
    uint8_t errors;
    uint16_t battery_mv;
    int16_t temperature_centi; /**< hundredths of a degree Celsius */
    uint32_t uptime_seconds;
    int16_t acceleration_centi[3]; /**< hundredths of m/s2, x, y and z */
    uint8_t hardware_version; /**< high nibble major, low nibble minor */
    uint8_t firmware_version; /**< the same */
    uint8_t type;             /**< high nibble firmware type, low nibble hardware type */
} tracker_status_t;

/** The status message of port 4 (0xF4). Writes TRACKER_MESSAGE_BYTES. */
void tracker_message_status(const tracker_status_t *status, uint8_t out[TRACKER_MESSAGE_BYTES]);

/** The short position of port 13 (0x93): the time of the fix, the place and how far it may be off. */
void tracker_message_position(uint32_t fix_unix_seconds, int32_t latitude_e7, int32_t longitude_e7,
                              uint16_t accuracy_m, uint8_t out[TRACKER_MESSAGE_BYTES]);

/** What a tracker that asked its GNSS receiver for a fix does next. */
typedef enum {
    TRACKER_FIX_WAIT,    /**< no fix since it asked, and time is left */
    TRACKER_FIX_NEW,     /**< a fix from after it asked: report it */
    TRACKER_FIX_NONE,    /**< no fix in the time allowed: no position this time, as on a collar */
} tracker_fix_t;

/**
 * A tracker asked for a fix at `asked_ms` and looks at `now_ms`. `has_fix` and `fix_age_seconds`
 * say when the receiver last had one; a fix counts when it is not older than the asking.
 */
tracker_fix_t tracker_fix_check(int64_t asked_ms, int64_t now_ms, bool has_fix, int64_t fix_age_seconds,
                                int64_t allowed_ms);

/** One stored message, as a collar keeps it in its flash log. */
typedef struct {
    uint8_t port;
    uint8_t message[TRACKER_MESSAGE_BYTES];
    uint32_t unix_seconds;    /**< when it was stored */
} tracker_record_t;

/** The messages waiting for a station, the oldest first. Kept in memory. */
typedef struct {
    tracker_record_t records[TRACKER_QUEUE_RECORDS];
    size_t count;
    uint32_t refused;         /**< messages that found the queue full */
} tracker_queue_t;

/** Keep a message. Returns false, and counts it, when the queue is full: nothing is overwritten. */
bool tracker_queue_add(tracker_queue_t *queue, uint8_t port, const uint8_t message[TRACKER_MESSAGE_BYTES],
                       uint32_t unix_seconds);

/** Take `count` records out, from index `first`; the ones after them move up. */
void tracker_queue_remove(tracker_queue_t *queue, size_t first, size_t count);

/**
 * The payload of a port 29 uplink: `count` records from index `first`, each as port, message
 * and time, back to back. Returns the number of bytes, 0 when they do not fit `capacity`.
 */
size_t tracker_records_payload(const tracker_queue_t *queue, size_t first, size_t count, uint8_t *out, size_t capacity);

/**
 * A device address of a tracker's own making, from four random bytes: in the range LoRaWAN
 * leaves to private and experimental networks (network id 0 or 1), and never zero.
 */
void tracker_random_address(const uint8_t random[4], uint8_t address[4]);

/** The credentials of a LoRaWAN device that was activated by hand (ABP). */
typedef struct {
    uint8_t address[4];       /**< DevAddr, high byte first as people write it */
    uint8_t network_key[16];  /**< NwkSKey, for the MIC */
    uint8_t application_key[16]; /**< AppSKey, for the payload */
} tracker_keys_t;

/**
 * An unconfirmed LoRaWAN 1.0 uplink: the payload encrypted with the application key and the
 * frame signed with the network key. Returns the frame's length, 0 when it does not fit or the
 * crypto failed.
 */
size_t tracker_lorawan_uplink(const tracker_keys_t *keys, uint16_t counter, uint8_t port, const uint8_t *payload,
                              size_t payload_bytes, uint8_t out[TRACKER_UPLINK_MAX]);

#ifdef __cplusplus
}
#endif
