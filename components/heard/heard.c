/* The station's own list of who it heard, behind a lock: see heard.h. */

#include "heard.h"

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

static heard_list_t s_list;
static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

void heard_note(heard_kind_t kind, const uint8_t *id, size_t id_bytes, int16_t rssi_dbm, int8_t snr_db)
{
    const int64_t now_ms = esp_timer_get_time() / 1000;
    portENTER_CRITICAL(&s_lock);
    heard_list_note(&s_list, kind, id, id_bytes, now_ms, rssi_dbm, snr_db);
    portEXIT_CRITICAL(&s_lock);
}

size_t heard_snapshot(heard_entry_t out[HEARD_LIST_ENTRIES], int64_t *now_ms)
{
    static heard_list_t copy;
    *now_ms = esp_timer_get_time() / 1000;
    portENTER_CRITICAL(&s_lock);
    copy = s_list;
    portEXIT_CRITICAL(&s_lock);
    return heard_list_newest_first(&copy, out);
}

void heard_clear(void)
{
    portENTER_CRITICAL(&s_lock);
    s_list = (heard_list_t){0};
    portEXIT_CRITICAL(&s_lock);
}
