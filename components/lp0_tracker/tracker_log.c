/*
 * The tracker's log, see tracker_log.h. C library only.
 */

#include "tracker_log.h"

#include <errno.h>
#include <string.h>

#define SECTOR_MARK   0x31474C54u /* "TLG1", low byte first */
#define HEADER_BYTES  8u
#define RECORD_BYTES  21u         /* port, message and time: what the CRC covers */
#define FLAGS_AT      21u
#define CRC_AT        22u
#define ERASED_BYTE   0xFFu

typedef enum {
    SLOT_BLANK,
    SLOT_GOOD,
    SLOT_BAD, /* a torn write, or bytes that are not ours */
} slot_state_t;

static uint16_t crc16(const uint8_t *bytes, size_t length)
{
    uint16_t crc = 0xFFFF; /* CRC-16/CCITT-FALSE */
    for (size_t i = 0; i < length; i++) {
        crc ^= (uint16_t)(bytes[i] << 8);
        for (int bit = 0; bit < 8; bit++) {
            crc = (uint16_t)((crc << 1) ^ (crc & 0x8000u ? 0x1021u : 0u));
        }
    }
    return crc;
}

static void put_le32(uint8_t *out, uint32_t value)
{
    out[0] = (uint8_t)value;
    out[1] = (uint8_t)(value >> 8);
    out[2] = (uint8_t)(value >> 16);
    out[3] = (uint8_t)(value >> 24);
}

static uint32_t get_le32(const uint8_t *in)
{
    return (uint32_t)in[0] | (uint32_t)in[1] << 8 | (uint32_t)in[2] << 16 | (uint32_t)in[3] << 24;
}

static uint32_t sector_offset(const tlog_t *log, uint32_t sector)
{
    return (sector % log->sectors) * log->flash.sector_bytes;
}

static uint32_t slot_offset(const tlog_t *log, uint32_t sector, uint32_t slot)
{
    return sector_offset(log, sector) + HEADER_BYTES + slot * TLOG_SLOT_BYTES;
}

/* True when the sector at this place in the flash is in use; `number` is then its number. */
static int read_header(const tlog_t *log, uint32_t index, bool *in_use, uint32_t *number)
{
    uint8_t raw[HEADER_BYTES];
    const int err = log->flash.read(log->flash.context, index * log->flash.sector_bytes, raw, sizeof(raw));
    if (err != 0) {
        return err;
    }
    *number = get_le32(raw + 4);
    *in_use = get_le32(raw) == SECTOR_MARK && *number % log->sectors == index;
    return 0;
}

static int read_slot(const tlog_t *log, uint32_t sector, uint32_t slot, uint8_t raw[TLOG_SLOT_BYTES],
                     slot_state_t *state)
{
    const int err = log->flash.read(log->flash.context, slot_offset(log, sector, slot), raw, TLOG_SLOT_BYTES);
    if (err != 0) {
        return err;
    }
    *state = SLOT_BLANK;
    for (size_t i = 0; i < TLOG_SLOT_BYTES; i++) {
        if (raw[i] != ERASED_BYTE) {
            *state = SLOT_BAD;
            break;
        }
    }
    if (*state == SLOT_BAD && crc16(raw, RECORD_BYTES) == (uint16_t)(raw[CRC_AT] | raw[CRC_AT + 1] << 8)) {
        *state = SLOT_GOOD;
    }
    return 0;
}

static void entry_from(const tlog_t *log, uint32_t sector, uint32_t slot, const uint8_t raw[TLOG_SLOT_BYTES],
                       tlog_entry_t *entry)
{
    entry->id = sector * log->slots + slot + 1u;
    entry->record.port = raw[0];
    memcpy(entry->record.message, raw + 1, TRACKER_MESSAGE_BYTES);
    entry->record.unix_seconds = get_le32(raw + 1 + TRACKER_MESSAGE_BYTES);
    entry->confirmed = (raw[FLAGS_AT] & TLOG_FLAG_LP0) == 0;
}

/* The slots of a sector that are written, as far as the log has got. */
static uint32_t slots_used(const tlog_t *log, uint32_t sector)
{
    return sector == log->head ? log->write_slot : log->slots;
}

/* The id the next record gets. */
static uint32_t next_id(const tlog_t *log)
{
    if (!log->used) {
        return log->next_sector * log->slots + 1u;
    }
    return log->head * log->slots + log->write_slot + 1u;
}

int tlog_open(tlog_t *log, const flog_flash_t *flash)
{
    if (log == NULL || flash == NULL || flash->read == NULL || flash->write == NULL || flash->erase_sector == NULL ||
        flash->sector_bytes < HEADER_BYTES + TLOG_SLOT_BYTES || flash->size_bytes % flash->sector_bytes != 0 ||
        flash->size_bytes / flash->sector_bytes < 2u) {
        return -EINVAL;
    }
    *log = (tlog_t){
        .flash = *flash,
        .sectors = flash->size_bytes / flash->sector_bytes,
        .slots = (flash->sector_bytes - HEADER_BYTES) / TLOG_SLOT_BYTES,
    };

    /* The sector with the highest number is the one that was being written. */
    for (uint32_t index = 0; index < log->sectors; index++) {
        bool in_use = false;
        uint32_t number = 0;
        const int err = read_header(log, index, &in_use, &number);
        if (err != 0) {
            return err;
        }
        if (in_use && (!log->used || number > log->head)) {
            log->used = true;
            log->head = number;
        }
    }
    if (!log->used) {
        log->first_unconfirmed = next_id(log);
        return 0;
    }
    /* The log is the unbroken row of sectors that ends there. */
    log->tail = log->head;
    while (log->tail > 0 && log->head - (log->tail - 1u) < log->sectors) {
        bool in_use = false;
        uint32_t number = 0;
        const int err = read_header(log, (log->tail - 1u) % log->sectors, &in_use, &number);
        if (err != 0) {
            return err;
        }
        if (!in_use || number != log->tail - 1u) {
            break;
        }
        log->tail--;
    }
    log->next_sector = log->head + 1u;

    bool found_unconfirmed = false;
    for (uint32_t sector = log->tail; sector <= log->head; sector++) {
        for (uint32_t slot = 0; slot < log->slots; slot++) {
            uint8_t raw[TLOG_SLOT_BYTES];
            slot_state_t state;
            const int err = read_slot(log, sector, slot, raw, &state);
            if (err != 0) {
                return err;
            }
            if (state != SLOT_BLANK && sector == log->head) {
                /* Writing goes on behind the last slot that holds anything, torn or not. */
                log->write_slot = slot + 1u;
            }
            if (state != SLOT_GOOD) {
                continue;
            }
            log->records++;
            log->positions += raw[0] == TRACKER_PORT_POSITION ? 1u : 0u;
            log->newest_seconds = get_le32(raw + 1 + TRACKER_MESSAGE_BYTES);
            if (raw[FLAGS_AT] & TLOG_FLAG_LP0) {
                log->unconfirmed++;
                log->unconfirmed_positions += raw[0] == TRACKER_PORT_POSITION ? 1u : 0u;
                if (!found_unconfirmed) {
                    found_unconfirmed = true;
                    log->first_unconfirmed = sector * log->slots + slot + 1u;
                }
            }
        }
    }
    if (!found_unconfirmed) {
        log->first_unconfirmed = next_id(log);
    }
    return 0;
}

uint32_t tlog_capacity(const tlog_t *log)
{
    return (log->sectors - 1u) * log->slots;
}

/* Take the records of the oldest sector out of the counts: it is about to be erased. */
static int forget_tail(tlog_t *log)
{
    for (uint32_t slot = 0; slot < log->slots; slot++) {
        uint8_t raw[TLOG_SLOT_BYTES];
        slot_state_t state;
        const int err = read_slot(log, log->tail, slot, raw, &state);
        if (err != 0) {
            return err;
        }
        if (state != SLOT_GOOD) {
            continue;
        }
        log->records--;
        log->positions -= raw[0] == TRACKER_PORT_POSITION ? 1u : 0u;
        if (raw[FLAGS_AT] & TLOG_FLAG_LP0) {
            log->unconfirmed--;
            log->unconfirmed_positions -= raw[0] == TRACKER_PORT_POSITION ? 1u : 0u;
            log->overwritten++;
        }
    }
    log->tail++;
    return 0;
}

/* Start sector `number`: erase its place, then write its header, the mark last. */
static int start_sector(tlog_t *log, uint32_t number)
{
    const uint32_t offset = sector_offset(log, number);
    uint8_t raw[HEADER_BYTES];
    put_le32(raw, SECTOR_MARK);
    put_le32(raw + 4, number);
    int err = log->flash.erase_sector(log->flash.context, offset);
    if (err == 0) {
        err = log->flash.write(log->flash.context, offset + 4u, raw + 4, 4);
    }
    if (err == 0) {
        err = log->flash.write(log->flash.context, offset, raw, 4);
    }
    uint8_t check[HEADER_BYTES];
    if (err == 0) {
        err = log->flash.read(log->flash.context, offset, check, sizeof(check));
    }
    if (err != 0 || memcmp(check, raw, sizeof(raw)) != 0) {
        return -EIO;
    }
    if (!log->used) {
        log->used = true;
        log->tail = number;
    }
    log->head = number;
    log->write_slot = 0;
    log->next_sector = number + 1u;
    return 0;
}

int tlog_append(tlog_t *log, const tracker_record_t *record, uint32_t *id)
{
    if (log == NULL || record == NULL) {
        return -EINVAL;
    }
    if (!log->used || log->write_slot >= log->slots) {
        /* A full ring gives up its oldest sector, as a collar's log does. */
        if (log->used && log->next_sector - log->tail >= log->sectors) {
            const int err = forget_tail(log);
            if (err != 0) {
                return err;
            }
        }
        const int err = start_sector(log, log->next_sector);
        if (err != 0) {
            return err;
        }
    }

    uint8_t raw[TLOG_SLOT_BYTES];
    raw[0] = record->port;
    memcpy(raw + 1, record->message, TRACKER_MESSAGE_BYTES);
    put_le32(raw + 1 + TRACKER_MESSAGE_BYTES, record->unix_seconds);
    raw[FLAGS_AT] = ERASED_BYTE;
    const uint16_t crc = crc16(raw, RECORD_BYTES);
    raw[CRC_AT] = (uint8_t)crc;
    raw[CRC_AT + 1] = (uint8_t)(crc >> 8);

    const uint32_t slot = log->write_slot;
    /* Whatever happens, this slot is not written a second time. */
    log->write_slot = slot + 1u;
    int err = log->flash.write(log->flash.context, slot_offset(log, log->head, slot), raw, sizeof(raw));
    uint8_t check[TLOG_SLOT_BYTES];
    if (err == 0) {
        err = log->flash.read(log->flash.context, slot_offset(log, log->head, slot), check, sizeof(check));
    }
    if (err != 0 || memcmp(check, raw, sizeof(raw)) != 0) {
        return -EIO;
    }
    log->records++;
    log->positions += record->port == TRACKER_PORT_POSITION ? 1u : 0u;
    log->newest_seconds = record->unix_seconds;
    log->unconfirmed++;
    log->unconfirmed_positions += record->port == TRACKER_PORT_POSITION ? 1u : 0u;
    if (id != NULL) {
        *id = log->head * log->slots + slot + 1u;
    }
    return 0;
}

int tlog_next_unconfirmed(tlog_t *log, uint32_t after, tlog_entry_t *entry)
{
    if (!log->used) {
        return -ENOENT;
    }
    uint32_t from = after + 1u;
    if (from < log->first_unconfirmed) {
        from = log->first_unconfirmed;
    }
    if (from < log->tail * log->slots + 1u) {
        from = log->tail * log->slots + 1u;
    }
    const bool from_first = from == log->first_unconfirmed;
    const uint32_t end = next_id(log);
    for (uint32_t id = from; id < end; id++) {
        const uint32_t sector = (id - 1u) / log->slots;
        const uint32_t slot = (id - 1u) % log->slots;
        uint8_t raw[TLOG_SLOT_BYTES];
        slot_state_t state;
        const int err = read_slot(log, sector, slot, raw, &state);
        if (err != 0) {
            return err;
        }
        if (state == SLOT_GOOD && (raw[FLAGS_AT] & TLOG_FLAG_LP0)) {
            entry_from(log, sector, slot, raw, entry);
            if (from_first) {
                log->first_unconfirmed = id;
            }
            return 0;
        }
    }
    if (from_first) {
        log->first_unconfirmed = end;
    }
    return -ENOENT;
}

int tlog_confirm(tlog_t *log, uint32_t id)
{
    if (!log->used || id == 0) {
        return -ENOENT;
    }
    const uint32_t sector = (id - 1u) / log->slots;
    const uint32_t slot = (id - 1u) % log->slots;
    if (sector < log->tail || sector > log->head || slot >= slots_used(log, sector)) {
        return -ENOENT;
    }
    uint8_t raw[TLOG_SLOT_BYTES];
    slot_state_t state;
    int err = read_slot(log, sector, slot, raw, &state);
    if (err != 0) {
        return err;
    }
    if (state != SLOT_GOOD) {
        return -ENOENT;
    }
    if ((raw[FLAGS_AT] & TLOG_FLAG_LP0) == 0) {
        return 0;
    }
    const uint8_t flags = (uint8_t)(raw[FLAGS_AT] & ~TLOG_FLAG_LP0);
    const uint32_t offset = slot_offset(log, sector, slot) + FLAGS_AT;
    err = log->flash.write(log->flash.context, offset, &flags, 1);
    uint8_t check = 0;
    if (err == 0) {
        err = log->flash.read(log->flash.context, offset, &check, 1);
    }
    if (err != 0 || check != flags) {
        return -EIO;
    }
    log->unconfirmed--;
    log->unconfirmed_positions -= raw[0] == TRACKER_PORT_POSITION ? 1u : 0u;
    if (id == log->first_unconfirmed) {
        log->first_unconfirmed = id + 1u;
    }
    return 0;
}

size_t tlog_newest(const tlog_t *log, tlog_entry_t *entries, size_t capacity)
{
    size_t count = 0;
    if (!log->used) {
        return 0;
    }
    const uint32_t first = log->tail * log->slots + 1u;
    for (uint32_t id = next_id(log); id-- > first && count < capacity;) {
        const uint32_t sector = (id - 1u) / log->slots;
        const uint32_t slot = (id - 1u) % log->slots;
        uint8_t raw[TLOG_SLOT_BYTES];
        slot_state_t state;
        if (read_slot(log, sector, slot, raw, &state) != 0) {
            break;
        }
        if (state == SLOT_GOOD) {
            entry_from(log, sector, slot, raw, &entries[count++]);
        }
    }
    return count;
}

int tlog_clear(tlog_t *log)
{
    /* From the oldest sector round the whole ring, so that nothing of another firmware stays either. */
    const uint32_t start = log->used ? log->tail % log->sectors : 0;
    int result = 0;
    for (uint32_t i = 0; i < log->sectors && result == 0; i++) {
        result = log->flash.erase_sector(log->flash.context, ((start + i) % log->sectors) * log->flash.sector_bytes);
    }
    if (result != 0) {
        return result;
    }
    log->used = false;
    log->write_slot = 0;
    log->records = 0;
    log->positions = 0;
    log->newest_seconds = 0;
    log->unconfirmed = 0;
    log->unconfirmed_positions = 0;
    log->first_unconfirmed = next_id(log);
    return 0;
}
