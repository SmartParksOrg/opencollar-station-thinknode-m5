/* Who the station heard: see heard_list.h. */

#include "heard_list.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

void heard_list_note(heard_list_t *list, heard_kind_t kind, const uint8_t *id, size_t id_bytes, int64_t now_ms,
                     int16_t rssi_dbm, int8_t snr_db)
{
    if (id_bytes == 0 || id_bytes > HEARD_ID_MAX_BYTES) {
        return;
    }
    heard_entry_t *place = &list->entries[0];
    for (size_t i = 0; i < HEARD_LIST_ENTRIES; i++) {
        heard_entry_t *entry = &list->entries[i];
        if (entry->id_bytes == id_bytes && entry->kind == kind && memcmp(entry->id, id, id_bytes) == 0) {
            place = entry;
            break;
        }
        /* Otherwise an unused entry, or else the sender that was silent the longest. */
        if (place->id_bytes != 0 && (entry->id_bytes == 0 || entry->last_ms < place->last_ms)) {
            place = entry;
        }
    }
    if (place->id_bytes != id_bytes || place->kind != kind || memcmp(place->id, id, id_bytes) != 0) {
        *place = (heard_entry_t){.kind = kind, .id_bytes = (uint8_t)id_bytes};
        memcpy(place->id, id, id_bytes);
    }
    if (place->frames < UINT32_MAX) {
        place->frames++;
    }
    place->last_ms = now_ms;
    place->rssi_dbm = rssi_dbm;
    place->snr_db = snr_db;
}

size_t heard_list_newest_first(const heard_list_t *list, heard_entry_t out[HEARD_LIST_ENTRIES])
{
    size_t count = 0;
    for (size_t i = 0; i < HEARD_LIST_ENTRIES; i++) {
        const heard_entry_t *entry = &list->entries[i];
        if (entry->id_bytes == 0) {
            continue;
        }
        /* Insertion sort: sixteen entries at most. */
        size_t at = count++;
        for (; at > 0 && out[at - 1].last_ms < entry->last_ms; at--) {
            out[at] = out[at - 1];
        }
        out[at] = *entry;
    }
    return count;
}

const char *heard_kind_name(heard_kind_t kind)
{
    switch (kind) {
    case HEARD_LP1_TRACKER:
        return "lp1_tracker";
    case HEARD_LP0_SENDER:
        return "lp0_sender";
    case HEARD_LP0_TRACKER:
        return "lp0_tracker";
    case HEARD_LP0_STATION:
        return "lp0_station";
    }
    return "unknown";
}

int heard_list_format(const heard_entry_t *entry, int64_t now_ms, char *out, size_t out_size)
{
    char id[2 * HEARD_ID_MAX_BYTES + 1];
    for (size_t i = 0; i < entry->id_bytes && i < HEARD_ID_MAX_BYTES; i++) {
        snprintf(id + 2 * i, 3, "%02X", entry->id[i]);
    }
    const int64_t age_ms = now_ms > entry->last_ms ? now_ms - entry->last_ms : 0;
    const int length = snprintf(out, out_size, "heard kind=%s id=%s frames=%" PRIu32 " age=%" PRId64 " rssi=%d snr=%d",
                                heard_kind_name(entry->kind), entry->id_bytes == 0 ? "-" : id, entry->frames,
                                age_ms / 1000, (int)entry->rssi_dbm, (int)entry->snr_db);
    return length > 0 && (size_t)length < out_size ? length : 0;
}
