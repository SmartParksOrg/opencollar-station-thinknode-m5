/*
 * The station's list of who it heard since it started. It lives in memory only: a restart
 * empties it. The stored frames in the frame log are the record that lasts.
 */

#pragma once

#include "heard_list.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Count one frame of a sender, now. Safe from any task. */
void heard_note(heard_kind_t kind, const uint8_t *id, size_t id_bytes, int16_t rssi_dbm, int8_t snr_db);

/** The senders, the one heard last first, and the clock their `last_ms` is on. Returns their number. */
size_t heard_snapshot(heard_entry_t out[HEARD_LIST_ENTRIES], int64_t *now_ms);

void heard_clear(void);

#ifdef __cplusplus
}
#endif
