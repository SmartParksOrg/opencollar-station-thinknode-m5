/*
 * The frame log, see frame_log_core.h. C library only.
 */

#include "frame_log_core.h"

#include <errno.h>
#include <string.h>

#define RECORD_MAGIC  0x4C46u /* "FL" */
#define HEADER_BYTES  12u
#define ERASED_BYTE   0xFFu

/* Header on flash, little endian: magic, length, sequence, CRC-32 of sequence and bytes. */
typedef struct {
    uint16_t magic;
    uint16_t length;
    uint32_t sequence;
    uint32_t crc;
} header_t;

static uint32_t crc32_update(uint32_t crc, const uint8_t *bytes, size_t length)
{
    crc = ~crc;
    for (size_t i = 0; i < length; i++) {
        crc ^= bytes[i];
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

static void put_le16(uint8_t *out, uint16_t value)
{
    out[0] = (uint8_t)value;
    out[1] = (uint8_t)(value >> 8);
}

static void put_le32(uint8_t *out, uint32_t value)
{
    put_le16(out, (uint16_t)value);
    put_le16(out + 2, (uint16_t)(value >> 16));
}

static uint32_t get_le32(const uint8_t *in)
{
    return (uint32_t)in[0] | (uint32_t)in[1] << 8 | (uint32_t)in[2] << 16 | (uint32_t)in[3] << 24;
}

static uint32_t record_crc(uint32_t sequence, const uint8_t *bytes, size_t length)
{
    uint8_t sequence_bytes[4];
    put_le32(sequence_bytes, sequence);
    return crc32_update(crc32_update(0, sequence_bytes, sizeof(sequence_bytes)), bytes, length);
}

static uint32_t sector_end(const flog_t *log, uint32_t offset)
{
    return (offset / log->flash.sector_bytes + 1u) * log->flash.sector_bytes;
}

static int read_header(const flog_t *log, uint32_t offset, header_t *header)
{
    uint8_t raw[HEADER_BYTES];
    const int err = log->flash.read(log->flash.context, offset, raw, sizeof(raw));
    if (err != 0) {
        return err;
    }
    header->magic = (uint16_t)(raw[0] | raw[1] << 8);
    header->length = (uint16_t)(raw[2] | raw[3] << 8);
    header->sequence = get_le32(raw + 4);
    header->crc = get_le32(raw + 8);
    return 0;
}

/*
 * The record at `offset`, checked. Returns 0 with the record in `bytes`, -ENOENT when
 * there is no good record there (erased flash, a torn write, or no room for a header).
 */
static int read_record(const flog_t *log, uint32_t offset, header_t *header, uint8_t *bytes)
{
    const uint32_t end = sector_end(log, offset);
    if (offset + HEADER_BYTES > end) {
        return -ENOENT;
    }
    int err = read_header(log, offset, header);
    if (err != 0) {
        return err;
    }
    if (header->magic != RECORD_MAGIC || header->length == 0 || header->length > FRAME_LOG_RECORD_MAX_BYTES ||
        offset + HEADER_BYTES + header->length > end) {
        return -ENOENT;
    }
    err = log->flash.read(log->flash.context, offset + HEADER_BYTES, bytes, header->length);
    if (err != 0) {
        return err;
    }
    return record_crc(header->sequence, bytes, header->length) == header->crc ? 0 : -ENOENT;
}

/* True when the flash from `offset` to the end of its sector is erased. */
static int rest_is_erased(const flog_t *log, uint32_t offset, bool *erased)
{
    uint8_t chunk[64];
    const uint32_t end = sector_end(log, offset);
    *erased = true;
    while (offset < end) {
        const size_t count = end - offset < sizeof(chunk) ? end - offset : sizeof(chunk);
        const int err = log->flash.read(log->flash.context, offset, chunk, count);
        if (err != 0) {
            return err;
        }
        for (size_t i = 0; i < count; i++) {
            if (chunk[i] != ERASED_BYTE) {
                *erased = false;
                return 0;
            }
        }
        offset += (uint32_t)count;
    }
    return 0;
}

int flog_open(flog_t *log, const flog_flash_t *flash, uint32_t sequence_floor)
{
    if (log == NULL || flash == NULL || flash->read == NULL || flash->write == NULL || flash->erase_sector == NULL ||
        flash->sector_bytes < HEADER_BYTES + 1u || flash->size_bytes == 0 ||
        flash->size_bytes % flash->sector_bytes != 0) {
        return -EINVAL;
    }
    *log = (flog_t){.flash = *flash, .write_offset = 0, .next_sequence = sequence_floor};

    static uint8_t bytes[FRAME_LOG_RECORD_MAX_BYTES];
    for (uint32_t sector = 0; sector < flash->size_bytes; sector += flash->sector_bytes) {
        const uint32_t end = sector + flash->sector_bytes;
        uint32_t offset = sector;
        header_t header;
        int err = -ENOENT;
        while (offset < end && (err = read_record(log, offset, &header, bytes)) == 0) {
            log->records++;
            if (header.sequence >= log->next_sequence) {
                log->next_sequence = header.sequence + 1u;
            }
            offset += HEADER_BYTES + header.length;
        }
        if (offset < end && err != -ENOENT) {
            return err;
        }
        bool erased = true; /* a sector filled to its last byte has no rest */
        if (offset < end) {
            err = rest_is_erased(log, offset, &erased);
            if (err != 0) {
                return err;
            }
        }
        /* Writing goes on after the last sector that was used: behind its records when
           what follows them is clean, in the next sector when a torn write left bytes. */
        if (offset > sector || !erased) {
            log->write_offset = erased ? offset : sector + flash->sector_bytes;
        }
    }
    return 0;
}

uint32_t flog_next_sequence(const flog_t *log)
{
    return log->next_sequence;
}

uint32_t flog_free_bytes(const flog_t *log)
{
    if (log->write_offset >= log->flash.size_bytes) {
        return 0;
    }
    const uint32_t here = sector_end(log, log->write_offset) - log->write_offset;
    const uint32_t room = here > HEADER_BYTES ? here - HEADER_BYTES : 0;
    const bool more_sectors = sector_end(log, log->write_offset) < log->flash.size_bytes;
    const uint32_t whole = log->flash.sector_bytes - HEADER_BYTES;
    const uint32_t best = more_sectors && whole > room ? whole : room;
    return best > FRAME_LOG_RECORD_MAX_BYTES ? FRAME_LOG_RECORD_MAX_BYTES : best;
}

int flog_append(flog_t *log, const void *bytes, size_t length)
{
    if (log == NULL || bytes == NULL) {
        return -EINVAL;
    }
    if (length == 0 || length > FRAME_LOG_RECORD_MAX_BYTES || HEADER_BYTES + length > log->flash.sector_bytes) {
        return -EMSGSIZE;
    }
    /* A record that does not fit in the rest of this sector starts the next one. */
    if (log->write_offset < log->flash.size_bytes &&
        log->write_offset + HEADER_BYTES + length > sector_end(log, log->write_offset)) {
        log->write_offset = sector_end(log, log->write_offset);
    }
    if (log->write_offset >= log->flash.size_bytes) {
        return -ENOSPC;
    }

    const uint32_t offset = log->write_offset;
    const uint32_t sequence = log->next_sequence;
    uint8_t raw[HEADER_BYTES];
    put_le16(raw, RECORD_MAGIC);
    put_le16(raw + 2, (uint16_t)length);
    put_le32(raw + 4, sequence);
    put_le32(raw + 8, record_crc(sequence, bytes, length));

    /* The bytes first, the header last: a record without a header does not exist yet. */
    int err = log->flash.write(log->flash.context, offset + HEADER_BYTES, bytes, length);
    if (err == 0) {
        err = log->flash.write(log->flash.context, offset, raw, sizeof(raw));
    }
    static uint8_t check[FRAME_LOG_RECORD_MAX_BYTES];
    header_t header;
    if (err == 0) {
        err = read_record(log, offset, &header, check);
    }
    if (err != 0 || header.sequence != sequence || header.length != length || memcmp(check, bytes, length) != 0) {
        /* The flash did not keep it. This sector is not trusted any more. */
        log->write_offset = sector_end(log, offset);
        return -EIO;
    }
    log->write_offset = offset + HEADER_BYTES + (uint32_t)length;
    log->records++;
    log->next_sequence = sequence + 1u;
    return 0;
}

void flog_rewind(flog_cursor_t *cursor)
{
    cursor->offset = 0;
}

int flog_next(const flog_t *log, flog_cursor_t *cursor, void *bytes, size_t capacity, size_t *length,
                   uint32_t *sequence)
{
    static uint8_t record[FRAME_LOG_RECORD_MAX_BYTES];
    while (cursor->offset < log->flash.size_bytes) {
        header_t header;
        const int err = read_record(log, cursor->offset, &header, record);
        if (err == 0) {
            if (header.length > capacity) {
                return -ENOBUFS;
            }
            memcpy(bytes, record, header.length);
            *length = header.length;
            *sequence = header.sequence;
            cursor->offset += HEADER_BYTES + header.length;
            return 0;
        }
        if (err != -ENOENT) {
            return err;
        }
        /* Nothing more in this sector. */
        cursor->offset = sector_end(log, cursor->offset);
    }
    return -ENOENT;
}

int flog_clear(flog_t *log)
{
    for (uint32_t sector = 0; sector < log->flash.size_bytes; sector += log->flash.sector_bytes) {
        const int err = log->flash.erase_sector(log->flash.context, sector);
        if (err != 0) {
            return err;
        }
    }
    log->write_offset = 0;
    log->records = 0;
    return 0;
}
