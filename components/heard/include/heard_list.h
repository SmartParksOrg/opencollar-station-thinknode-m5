/*
 * Who the station heard: the last senders, each with how often, how long ago and how
 * strong. Plain C without ESP-IDF, so the host tests build it too.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HEARD_LIST_ENTRIES 16
#define HEARD_ID_MAX_BYTES 8
/** Room for one reply line of heard_list_format(). */
#define HEARD_LINE_MAX_CHARS 96

typedef enum {
    HEARD_LP1_TRACKER, /**< a LoRaWAN uplink in LP1 monitor mode; known by its device address */
    HEARD_LP0_SENDER,  /**< an LP0 frame in LP0 listen mode; known by the address in its header */
    HEARD_LP0_TRACKER, /**< a tracker whose frames the LP0 station took; known by its EUI */
    HEARD_LP0_STATION, /**< another station whose STATUS the LP0 station stored; known by its EUI */
} heard_kind_t;

typedef struct {
    heard_kind_t kind;
    uint8_t id[HEARD_ID_MAX_BYTES]; /**< four bytes of address or eight of EUI, high byte first */
    uint8_t id_bytes;               /**< 0 for an unused entry */
    uint32_t frames;
    int64_t last_ms;                /**< on the clock the caller gives to heard_list_note() */
    int16_t rssi_dbm;               /**< of the last frame */
    int8_t snr_db;
} heard_entry_t;

typedef struct {
    heard_entry_t entries[HEARD_LIST_ENTRIES];
} heard_list_t;

/**
 * Count one frame of a sender. A sender not yet in a full list takes the place of the one
 * that was silent the longest. An id longer than HEARD_ID_MAX_BYTES or of no bytes is ignored.
 */
void heard_list_note(heard_list_t *list, heard_kind_t kind, const uint8_t *id, size_t id_bytes, int64_t now_ms,
                     int16_t rssi_dbm, int8_t snr_db);

/** The senders, the one heard last first. Returns how many of `out` are filled. */
size_t heard_list_newest_first(const heard_list_t *list, heard_entry_t out[HEARD_LIST_ENTRIES]);

/** "lp1_tracker", "lp0_sender", "lp0_tracker" or "lp0_station". */
const char *heard_kind_name(heard_kind_t kind);

/**
 * One sender as a reply line: `heard kind= id= frames= age= rssi= snr=`, with `age` in whole
 * seconds before `now_ms`. Returns the length, or 0 when `out` is too small.
 */
int heard_list_format(const heard_entry_t *entry, int64_t now_ms, char *out, size_t out_size);

#ifdef __cplusplus
}
#endif
