/*
 * What time it is, see timekeeping.h.
 */

#include "timekeeping.h"

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static timekeeping_source_t s_source = TIMEKEEPING_NONE;
static int64_t s_unix_at_start; /* Unix seconds when the uptime clock stood at zero */

bool timekeeping_set(int64_t unix_seconds, timekeeping_source_t source)
{
    if (unix_seconds < TIMEKEEPING_EARLIEST_UNIX || source == TIMEKEEPING_NONE) {
        return false;
    }
    const int64_t at_start = unix_seconds - esp_timer_get_time() / 1000000;
    bool taken = false;
    portENTER_CRITICAL(&s_lock);
    if (source >= s_source) {
        s_source = source;
        s_unix_at_start = at_start;
        taken = true;
    }
    portEXIT_CRITICAL(&s_lock);
    return taken;
}

int64_t timekeeping_unix_at(int64_t uptime_us, timekeeping_source_t *source)
{
    portENTER_CRITICAL(&s_lock);
    const timekeeping_source_t current = s_source;
    const int64_t at_start = s_unix_at_start;
    portEXIT_CRITICAL(&s_lock);
    if (source != NULL) {
        *source = current;
    }
    return at_start + uptime_us / 1000000;
}

int64_t timekeeping_now(timekeeping_source_t *source)
{
    return timekeeping_unix_at(esp_timer_get_time(), source);
}

const char *timekeeping_source_name(timekeeping_source_t source)
{
    static const char *const NAMES[] = {"none", "host", "rtc", "gnss"};
    return NAMES[source];
}
