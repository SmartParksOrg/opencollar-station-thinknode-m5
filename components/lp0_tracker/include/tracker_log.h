/*
 * The tracker's log: every message it made, kept in flash as a collar keeps its flash log.
 *
 * A record stays in the log after a station has confirmed it; a flag on the record says so,
 * as the send flags of the OpenCollar Edge firmware do. The log is a ring: when it is full,
 * the sector with the oldest records is erased for the new ones, confirmed or not. Only a
 * clear empties it.
 *
 * Layout. The flash is a row of sectors. A sector that is in use starts with eight bytes, a
 * mark and the sector's number in the life of the log; number n lies in sector n modulo the
 * number of sectors, so a record's place follows from its id. After that come slots of 24
 * bytes: port, message, time, flags and a CRC-16 of the first three. A slot is written once.
 * Later only bits of its flags byte are cleared, which a NOR flash can do in place. A slot
 * that a power cut left half written fails its CRC and is skipped.
 *
 * C library only; it reaches the flash through the three functions of the frame log, so the
 * host tests run it on a flash made of memory, power cuts included.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "frame_log_core.h"
#include "tracker_messages.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The bit of a record's flags that is cleared when a station has it: bit 3, as in the collar firmware. */
#define TLOG_FLAG_LP0   0x08u
#define TLOG_SLOT_BYTES 24u

typedef struct {
    flog_flash_t flash;
    uint32_t sectors;
    uint32_t slots;             /**< per sector */
    bool used;                  /**< a sector is in use; the fields below mean something */
    uint32_t tail;              /**< number of the oldest sector in use */
    uint32_t head;              /**< number of the sector that is being written */
    uint32_t write_slot;        /**< the next free slot of the head sector; `slots` when it is full */
    uint32_t next_sector;       /**< the number the next new sector gets */
    uint32_t records;
    uint32_t positions;         /**< records of port 13; the others are status messages */
    uint32_t newest_seconds;    /**< the time in the newest record; 0 for an empty log */
    uint32_t unconfirmed;
    uint32_t unconfirmed_positions; /**< of the unconfirmed records, those of port 13 */
    uint32_t overwritten;       /**< unconfirmed records erased for new ones, since the log was opened */
    uint32_t first_unconfirmed; /**< no record with a lower id is unconfirmed */
} tlog_t;

typedef struct {
    uint32_t id;                /**< counts up with every record; starts again at 1 only after a clear and a restart */
    tracker_record_t record;
    bool confirmed;
} tlog_entry_t;

/** Find the records that are in the flash. Returns 0, or a negative errno value. */
int tlog_open(tlog_t *log, const flog_flash_t *flash);

/** How many records the log holds at least before the oldest are erased for new ones. */
uint32_t tlog_capacity(const tlog_t *log);

/**
 * Store a record and read it back. Returns 0 with its id only when it is safely in flash,
 * -EIO when the flash did not keep it.
 */
int tlog_append(tlog_t *log, const tracker_record_t *record, uint32_t *id);

/** The oldest unconfirmed record with an id above `after`; 0 for the very oldest. -ENOENT when there is none. */
int tlog_next_unconfirmed(tlog_t *log, uint32_t after, tlog_entry_t *entry);

/**
 * A station has the record: clear its flag, and read it back. Returns 0, also when it was
 * confirmed before, -ENOENT when the record is no longer in the log.
 */
int tlog_confirm(tlog_t *log, uint32_t id);

/** The newest records, the newest first, at most `capacity` of them. Returns how many. */
size_t tlog_newest(const tlog_t *log, tlog_entry_t *entries, size_t capacity);

/**
 * Erase everything, the oldest sector first: after a power cut during a clear, what is left
 * is still a log, and a second clear finishes it. Ids go on until the device restarts.
 */
int tlog_clear(tlog_t *log);

#ifdef __cplusplus
}
#endif
