/*
 * The frame log: received frames kept in flash until a host has taken them.
 *
 * This file and frame_log_core.c use the C library only and reach the flash through three
 * functions, so the host tests run the same code on a flash made of memory, power cuts
 * included. frame_log.h is the station's side of it.
 *
 * Layout. The partition is a row of sectors. A record is a 12-byte header and its bytes,
 * and never crosses a sector boundary. Records are only added; nothing is changed in
 * place. A record counts as stored when it has been read back and its checksum is right.
 * After a power cut, what is left of a half-written record is skipped together with the
 * rest of its sector, and no bad record is ever handed out.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FRAME_LOG_RECORD_MAX_BYTES 1024

/** The flash under the log. Each function returns 0, or a negative errno value. */
typedef struct {
    int (*read)(void *context, uint32_t offset, void *bytes, size_t length);
    /** NOR flash: a write can only turn ones into zeros. */
    int (*write)(void *context, uint32_t offset, const void *bytes, size_t length);
    int (*erase_sector)(void *context, uint32_t offset);
    void *context;
    uint32_t size_bytes;   /**< A whole number of sectors. */
    uint32_t sector_bytes;
} flog_flash_t;

typedef struct {
    flog_flash_t flash;
    uint32_t write_offset; /**< Where the next record goes; size_bytes when the log is full. */
    uint32_t records;
    uint32_t next_sequence;
} flog_t;

/** A place in the log, for reading from the start to the end. */
typedef struct {
    uint32_t offset;
} flog_cursor_t;

/**
 * Find the records that are in the flash. `sequence_floor` is the lowest sequence number
 * the next record may get; the log continues after its own last record when that is higher.
 */
int flog_open(flog_t *log, const flog_flash_t *flash, uint32_t sequence_floor);

/** The sequence number the next stored record gets. */
uint32_t flog_next_sequence(const flog_t *log);

/**
 * Store one record and read it back. Returns 0 only when the record is safely in flash,
 * -ENOSPC when the log is full, -EMSGSIZE for an empty or too long record, -EIO when the
 * flash did not keep it.
 */
int flog_append(flog_t *log, const void *bytes, size_t length);

/** Bytes that still fit as one record, 0 when the log is full. */
uint32_t flog_free_bytes(const flog_t *log);

void flog_rewind(flog_cursor_t *cursor);

/**
 * Read the next record. Returns 0 and fills `length` and `sequence`, -ENOENT at the end,
 * -ENOBUFS when `capacity` is too small for the record.
 */
int flog_next(const flog_t *log, flog_cursor_t *cursor, void *bytes, size_t capacity, size_t *length,
                   uint32_t *sequence);

/** Erase everything. Sequence numbers go on from where they were. */
int flog_clear(flog_t *log);

#ifdef __cplusplus
}
#endif
