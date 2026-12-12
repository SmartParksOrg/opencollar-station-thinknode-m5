/*
 * The frame log on the station: the `frames` partition, with the sequence numbers kept
 * across a clear in the `cfg` partition. The log itself is frame_log_core.c.
 *
 * The last FRAME_LOG_TRACKER_BYTES of the partition are not the station's: a device in
 * tracker mode keeps its own log there (tracker_log.h).
 *
 * A frame received in an LP0 session is stored here before the station confirms it to the
 * tracker (ARCHITECTURE.md, "Storage comes before any receipt").
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#include "frame_log_core.h"

#ifdef __cplusplus
extern "C" {
#endif

/** The end of the `frames` partition that is set aside for a tracker's log: 16 sectors. */
#define FRAME_LOG_TRACKER_BYTES 0x10000u

typedef struct {
    uint32_t records;
    uint32_t next_sequence;
    uint32_t free_bytes; /**< room for one more record, 0 when the log is full */
    uint32_t used_percent; /**< how far the log is written, 100 when it is full */
    uint32_t first_unacknowledged; /**< the lowest sequence number a host has not confirmed */
} frame_log_info_t;

/** Called with each stored record, in order. Return false to stop. */
typedef bool (*frame_log_visit_t)(const char *record, size_t length, uint32_t sequence, void *arg);

/** Find the log in flash. Call once, before any other function here. */
esp_err_t frame_log_init(void);

/**
 * The flash set aside for a tracker's log, after frame_log_init(). False when a station
 * filled its log into that end before it was set aside: those frames are kept, and the end
 * is free after the log was cleared and the device restarted.
 */
bool frame_log_tracker_flash(flog_flash_t *flash);

/** The sequence number the next stored record gets. One task stores; it asks first. */
uint32_t frame_log_next_sequence(void);

/**
 * Store one record. ESP_OK means it is in flash and was read back. ESP_ERR_NO_MEM means
 * the log is full: the caller must not confirm the frame to anyone.
 */
esp_err_t frame_log_store(const char *record, size_t length);

void frame_log_info(frame_log_info_t *info);

/** Hand every stored record to `visit`. */
esp_err_t frame_log_read_all(frame_log_visit_t visit, void *arg);

/** Hand the stored records from sequence number `from` on to `visit`. */
esp_err_t frame_log_read_from(uint32_t from, frame_log_visit_t visit, void *arg);

/**
 * A host confirms that it safely has every record up to and including `through`. The
 * station remembers it. When that covers everything stored, the log is erased: only then,
 * because a log can only be erased as a whole.
 */
esp_err_t frame_log_acknowledge(uint32_t through);

/** Erase the log, after a host has taken the records. Sequence numbers go on. */
esp_err_t frame_log_clear(void);

#ifdef __cplusplus
}
#endif
