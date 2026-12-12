/*
 * The station's commands, see control.h and protocol/serial.md.
 */

#include "control.h"

#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "sdkconfig.h"

#include "board.h"
#include "capture.h"
#include "control_line.h"
#include "control_ota.h"
#include "frame_log.h"
#include "heard.h"
#include "lp0_station.h"
#include "lp0_tracker.h"
#include "radio.h"
#include "timekeeping.h"
#include "transfer_ble.h"
#include "ui.h"

#define PROTOCOL_VERSION    1
#if CONFIG_STATION_RADIO_TX_ENABLE
#define STATION_BUILD       1
#else
#define STATION_BUILD       0
#endif
#define FRAMES_PER_READ_MAX 64u

typedef struct {
    control_request_t request;
    control_reply_t reply;
    void *arg;
    uint32_t sent;
    uint32_t limit;
    uint32_t last_sequence;
} context_t;

/* One reply line: framed for a framed request, plain with "> " for a person. */
static void respond(const context_t *context, const char *format, ...)
{
    static char text[CONTROL_LINE_MAX_CHARS];
    static char line[CONTROL_LINE_MAX_CHARS + 32];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(text, sizeof(text), format, arguments);
    va_end(arguments);
    if (context->request.framed) {
        if (control_line_format(line, sizeof(line), context->request.id, text) < 0) {
            control_line_format(line, sizeof(line), context->request.id, "err too_long");
        }
    } else {
        snprintf(line, sizeof(line), "> %s\n", text);
    }
    context->reply(line, context->arg);
}

/* The mode by its name: one of the two that transmit, or what the radio listens to. */
static const char *mode_name(void)
{
#if CONFIG_STATION_RADIO_TX_ENABLE
    if (lp0_tracker_active()) {
        return "lp0_tracker";
    }
    if (lp0_station_active()) {
        return "lp0_station";
    }
#endif
    return radio_profile()->name;
}

/* What the station is doing, in one word: the passive modes only ever listen. */
static const char *station_state(void)
{
#if CONFIG_STATION_RADIO_TX_ENABLE
    if (lp0_tracker_active()) {
        return lp0_tracker_state();
    }
    if (lp0_station_active()) {
        return lp0_station_state();
    }
#endif
    return "listening";
}

#if CONFIG_STATION_RADIO_TX_ENABLE
/* The station mode and the tracker mode never run together. */
static esp_err_t begin_station(void)
{
    lp0_tracker_end();
    return lp0_station_begin();
}

static void end_transmitting_modes(void)
{
    lp0_tracker_end();
    lp0_station_end(); /* a visit in progress is dropped; what was stored stays */
}
#endif

/* ---- the commands ---- */

static void on_info(const context_t *context)
{
    const esp_app_desc_t *app = esp_app_get_description();
    respond(context, "ok eui=%s fw=%s proto=%d build=%s pcb=%s", capture_station_eui(), app->version, PROTOCOL_VERSION,
#if CONFIG_STATION_RADIO_TX_ENABLE
            "lp0_station",
#else
            "receive_only",
#endif
            board_pcb_revision() == BOARD_PCB_V2_0 ? "2.0" : "1.0");
}

static void on_status(const context_t *context)
{
    frame_log_info_t log;
    frame_log_info(&log);
    radio_counters_t radio;
    radio_counters(&radio);
    timekeeping_source_t source;
    const int64_t now = timekeeping_now(&source);
    int32_t latitude = 0, longitude = 0;
    int64_t fix_age = 0;
    const bool has_fix = timekeeping_position(&latitude, &longitude, &fix_age);
    timekeeping_gnss_t gnss;
    timekeeping_gnss(&gnss);
    respond(context,
            "ok mode=%s state=%s stored=%" PRIu32 " first_unacked=%" PRIu32 " next_seq=%" PRIu32
            " full=%d time=%lld time_source=%s uptime=%lld rx=%" PRIu32 " crc_errors=%" PRIu32 " dropped=%" PRIu32
            " battery_mv=%u usb=%d ble=%d gnss=%s gnss_age=%lld sats=%u accuracy_m=%u lat=%s%ld.%07ld lon=%s%ld.%07ld fix_age=%lld"
            " sound=%d",
            mode_name(), station_state(), log.records, log.first_unacknowledged,
            log.next_sequence, log.free_bytes == 0, (long long)now, timekeeping_source_name(source),
            (long long)(esp_timer_get_time() / 1000000), radio.frames, radio.crc_errors, radio.dropped,
            (unsigned)ui_battery_mv(), (int)ui_usb_power(), (int)transfer_ble_is_on(), timekeeping_gnss_state_name(gnss.state),
            (long long)gnss.state_seconds, (unsigned)gnss.satellites, (unsigned)gnss.accuracy_m,
            latitude < 0 ? "-" : "",
            labs(latitude) / 10000000, labs(latitude) % 10000000, longitude < 0 ? "-" : "", labs(longitude) / 10000000,
            labs(longitude) % 10000000,
            (long long)(has_fix ? fix_age : -1), (int)ui_sound());
}

static void on_time(const context_t *context, const char *arguments)
{
    long long unix_seconds;
    if (sscanf(arguments, "set %lld", &unix_seconds) != 1) {
        respond(context, "err usage time set <unix seconds>");
    } else if (!timekeeping_set(unix_seconds, TIMEKEEPING_HOST)) {
        respond(context, "err refused"); /* before 2024, or the station has a better clock */
    } else {
        respond(context, "ok time=%lld time_source=host", unix_seconds);
    }
}

static void on_radio(const context_t *context, const char *arguments)
{
    radio_profile_id_t profile;
    if (strcmp(arguments, "get") == 0) {
        const radio_profile_t *now = radio_profile();
        respond(context, "ok mode=%s hz=%" PRIu32 " sf=%u bw=%u", mode_name(),
                now->frequency_hz, now->spreading_factor, now->bandwidth_khz);
        return;
    }
    if (strncmp(arguments, "set ", 4) == 0) {
        arguments += 4;
    }
#if CONFIG_STATION_RADIO_TX_ENABLE
    if (strcmp(arguments, "station") == 0) {
        respond(context, begin_station() == ESP_OK ? "ok mode=lp0_station" : "err not_provisioned");
        return;
    }
    if (strcmp(arguments, "tracker") == 0) {
        respond(context, lp0_tracker_begin() == ESP_OK ? "ok mode=lp0_tracker" : "err not_provisioned");
        return;
    }
#endif
    if (radio_profile_by_name(arguments, &profile) != ESP_OK) {
        respond(context, "err usage radio get | radio set lp1|lp0%s", STATION_BUILD ? "|station|tracker" : "");
        return;
    }
#if CONFIG_STATION_RADIO_TX_ENABLE
    end_transmitting_modes();
#endif
    if (radio_set_profile(profile) != ESP_OK) {
        respond(context, "err radio");
        return;
    }
    respond(context, "ok mode=%s", arguments);
}

static bool send_frame(const char *record, size_t length, uint32_t sequence, void *arg)
{
    context_t *context = arg;
    if (context->sent >= context->limit) {
        return false;
    }
    /* The stored line without its newline; the reply line ends itself. */
    respond(context, "frame %" PRIu32 " %.*s", sequence, (int)(length > 0 && record[length - 1] == '\n' ? length - 1 : length),
            record);
    context->sent++;
    context->last_sequence = sequence;
    return true;
}

static void on_frames(context_t *context, const char *arguments)
{
    frame_log_info_t log;
    frame_log_info(&log);
    unsigned long from = log.first_unacknowledged, limit = FRAMES_PER_READ_MAX, through;
    if (strcmp(arguments, "clear") == 0) {
        respond(context, frame_log_clear() == ESP_OK ? "ok" : "err flash");
    } else if (sscanf(arguments, "ack %lu", &through) == 1) {
        if (frame_log_acknowledge((uint32_t)through) != ESP_OK) {
            respond(context, "err flash");
            return;
        }
        frame_log_info(&log);
        respond(context, "ok stored=%" PRIu32 " first_unacked=%" PRIu32, log.records, log.first_unacknowledged);
    } else if (strcmp(arguments, "read") == 0 || sscanf(arguments, "read %lu %lu", &from, &limit) >= 1) {
        context->limit = limit < FRAMES_PER_READ_MAX ? (uint32_t)limit : FRAMES_PER_READ_MAX;
        context->sent = 0;
        context->last_sequence = (uint32_t)from;
        if (frame_log_read_from((uint32_t)from, send_frame, context) != ESP_OK) {
            respond(context, "err flash");
            return;
        }
        /* `more` tells the host to ask again, from the frame after the last one it got. */
        const uint32_t next = context->sent > 0 ? context->last_sequence + 1 : (uint32_t)from;
        respond(context, "ok count=%" PRIu32 " next=%" PRIu32 " more=%d", context->sent, next, next < log.next_sequence &&
                                                                                                     context->sent >= context->limit);
    } else {
        respond(context, "err usage frames read [from [count]] | frames ack <through> | frames clear");
    }
}

#if CONFIG_STATION_RADIO_TX_ENABLE
static void on_lp0(const context_t *context, const char *arguments)
{
    unsigned id, count;
    if (strncmp(arguments, "key ", 4) == 0 && strlen(arguments + 4) == 32) {
        uint8_t key[16];
        for (int i = 0; i < 16; i++) {
            unsigned byte;
            if (sscanf(arguments + 4 + 2 * i, "%2x", &byte) != 1) {
                respond(context, "err usage lp0 key <32 hex digits>");
                return;
            }
            key[i] = (uint8_t)byte;
        }
        /* The key never goes to the log; "lp0 get" gives it back to a host. */
        respond(context, lp0_station_set_key(key) == ESP_OK ? "ok" : "err flash");
    } else if (strcmp(arguments, "get") == 0) {
        lp0_station_settings_t settings;
        lp0_station_get_settings(&settings);
        char key[33] = "none";
        for (int i = 0; settings.has_key && i < 16; i++) {
            snprintf(key + 2 * i, 3, "%02X", settings.key[i]);
        }
        respond(context,
                "ok key=%s id=%u count=%u region=%u bounds=%d listen_hz=%" PRIu32 " answer_hz=%" PRIu32
                " sf=%u bw=%u cr=%u power=%d cycled=%d active=%d",
                key, settings.id, settings.count, settings.radio.region, (int)settings.radio.region_bounds,
                settings.radio.listen_hz, settings.radio.answer_hz, settings.radio.spreading_factor,
                settings.radio.bandwidth_khz, settings.radio.coding_rate, (int)settings.radio.power_dbm,
                (int)settings.cycled_listen, (int)lp0_station_active());
    } else if (strncmp(arguments, "set ", 4) == 0) {
        /* "lp0 set name=value ...": the radio settings named are changed, the others stay. */
        lp0_station_settings_t settings;
        lp0_station_get_settings(&settings);
        lp0_station_radio_t radio = settings.radio;
        char copy[160];
        snprintf(copy, sizeof(copy), "%s", arguments + 4);
        bool understood = true;
        for (char *token = strtok(copy, " "); token != NULL && understood; token = strtok(NULL, " ")) {
            char *equals = strchr(token, '=');
            if (equals == NULL) {
                understood = false;
                break;
            }
            *equals = '\0';
            const long value = strtol(equals + 1, NULL, 10);
            if (strcmp(token, "region") == 0) {
                radio.region = (uint8_t)value;
            } else if (strcmp(token, "bounds") == 0) {
                radio.region_bounds = value != 0;
            } else if (strcmp(token, "listen_hz") == 0) {
                radio.listen_hz = (uint32_t)value;
            } else if (strcmp(token, "answer_hz") == 0) {
                radio.answer_hz = (uint32_t)value;
            } else if (strcmp(token, "sf") == 0) {
                radio.spreading_factor = (uint8_t)value;
            } else if (strcmp(token, "bw") == 0) {
                radio.bandwidth_khz = (uint16_t)value;
            } else if (strcmp(token, "cr") == 0) {
                radio.coding_rate = (uint8_t)value;
            } else if (strcmp(token, "power") == 0) {
                radio.power_dbm = (int8_t)value;
            } else {
                understood = false;
            }
        }
        if (!understood) {
            respond(context, "err usage lp0 set region= bounds= listen_hz= answer_hz= sf= bw= cr= power=");
        } else {
            esp_err_t err = lp0_station_set_radio(&radio);
            if (err == ESP_OK && lp0_tracker_active()) {
                err = lp0_tracker_begin(); /* a tracker that is running goes on with the new settings */
            }
            respond(context, err == ESP_OK ? "ok" : "err refused");
        }
    } else if (sscanf(arguments, "place %u %u", &id, &count) == 2) {
        respond(context, count > 0 && count <= 255 && id < count && lp0_station_set_place((uint8_t)id, (uint8_t)count) == ESP_OK
                             ? "ok"
                             : "err usage lp0 place <id> <count>, the id below the count");
    } else if (strcmp(arguments, "start") == 0) {
        respond(context, begin_station() == ESP_OK ? "ok mode=lp0_station" : "err not_provisioned");
    } else if (strcmp(arguments, "stop") == 0) {
        end_transmitting_modes();
        respond(context, radio_set_profile(RADIO_PROFILE_LP1_MONITOR) == ESP_OK ? "ok mode=lp1_monitor" : "err radio");
    } else {
        respond(context, "err usage lp0 get | lp0 key <32 hex digits> | lp0 place <id> <count> | lp0 set name=value ... | lp0 start | lp0 stop");
    }
}

/* Hex digits to bytes. True when `text` is exactly `count` bytes of them. */
static bool parse_hex(const char *text, uint8_t *bytes, size_t count)
{
    if (strlen(text) != 2 * count) {
        return false;
    }
    for (size_t i = 0; i < count; i++) {
        unsigned byte;
        if (sscanf(text + 2 * i, "%2x", &byte) != 1) {
            return false;
        }
        bytes[i] = (uint8_t)byte;
    }
    return true;
}

static void format_hex(char *out, const uint8_t *bytes, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        snprintf(out + 2 * i, 3, "%02X", bytes[i]);
    }
}

/* The tracker: its own address and keys, its intervals, and its mode. */
static void on_tracker(const context_t *context, const char *arguments)
{
    lp0_tracker_settings_t settings;
    lp0_tracker_get_settings(&settings);
    if (strcmp(arguments, "get") == 0) {
        char address[9] = "none", network_key[33] = "none", application_key[33] = "none", eui[17];
        if (settings.has_address) {
            format_hex(address, settings.address, sizeof(settings.address));
        }
        if (settings.has_network_key) {
            format_hex(network_key, settings.network_key, sizeof(settings.network_key));
        }
        if (settings.has_application_key) {
            format_hex(application_key, settings.application_key, sizeof(settings.application_key));
        }
        format_hex(eui, settings.eui, sizeof(settings.eui));
        lp0_tracker_counts_t counts;
        lp0_tracker_get_counts(&counts);
        respond(context,
                "ok devaddr=%s nwkskey=%s appskey=%s eui=%s status_s=%" PRIu32 " position_s=%" PRIu32 " visit_s=%" PRIu32
                " active=%d state=%s queued=%" PRIu32 " stored=%" PRIu32 " capacity=%" PRIu32 " overwritten=%" PRIu32
                " discovers=%" PRIu32 " unanswered=%" PRIu32
                " complete=%" PRIu32 " partial=%" PRIu32 " lost=%" PRIu32 " frames_confirmed=%" PRIu32
                " messages_confirmed=%" PRIu32 " next_visit_s=%" PRIu32,
                address, network_key, application_key, eui, settings.status_seconds, settings.position_seconds,
                settings.visit_seconds, (int)lp0_tracker_active(), lp0_tracker_state(), counts.queued, counts.stored,
                counts.capacity, counts.overwritten,
                counts.discovers, counts.unanswered, counts.visits_complete, counts.visits_partial, counts.visits_lost,
                counts.frames_confirmed, counts.messages_confirmed, counts.next_visit_seconds);
    } else if (strncmp(arguments, "set ", 4) == 0) {
        /* "tracker set name=value ...": the settings named are changed, the others stay. */
        char copy[200];
        snprintf(copy, sizeof(copy), "%s", arguments + 4);
        bool understood = strlen(arguments + 4) < sizeof(copy);
        for (char *token = strtok(copy, " "); token != NULL && understood; token = strtok(NULL, " ")) {
            char *equals = strchr(token, '=');
            if (equals == NULL) {
                understood = false;
                break;
            }
            *equals = '\0';
            const char *value = equals + 1;
            if (strcmp(token, "devaddr") == 0) {
                understood = settings.has_address = parse_hex(value, settings.address, sizeof(settings.address));
            } else if (strcmp(token, "nwkskey") == 0) {
                understood = settings.has_network_key =
                    parse_hex(value, settings.network_key, sizeof(settings.network_key));
            } else if (strcmp(token, "appskey") == 0) {
                understood = settings.has_application_key =
                    parse_hex(value, settings.application_key, sizeof(settings.application_key));
            } else if (strcmp(token, "eui") == 0) {
                understood = parse_hex(value, settings.eui, sizeof(settings.eui));
            } else if (strcmp(token, "status_s") == 0) {
                settings.status_seconds = (uint32_t)strtoul(value, NULL, 10);
            } else if (strcmp(token, "position_s") == 0) {
                settings.position_seconds = (uint32_t)strtoul(value, NULL, 10);
            } else if (strcmp(token, "visit_s") == 0) {
                settings.visit_seconds = (uint32_t)strtoul(value, NULL, 10);
            } else {
                understood = false;
            }
        }
        if (!understood) {
            respond(context, "err usage tracker set devaddr=<8 hex> nwkskey=<32 hex> appskey=<32 hex> eui=<16 hex> "
                             "status_s= position_s= visit_s=");
        } else {
            respond(context, lp0_tracker_set_settings(&settings) == ESP_OK ? "ok" : "err refused");
        }
    } else if (strcmp(arguments, "start") == 0) {
        respond(context, lp0_tracker_begin() == ESP_OK ? "ok mode=lp0_tracker" : "err not_provisioned");
    } else if (strcmp(arguments, "stop") == 0) {
        end_transmitting_modes();
        respond(context, radio_set_profile(RADIO_PROFILE_LP1_MONITOR) == ESP_OK ? "ok mode=lp1_monitor" : "err radio");
    } else if (strcmp(arguments, "send") == 0) {
        respond(context, lp0_tracker_send_now() == ESP_OK ? "ok" : "err not_active");
    } else if (strcmp(arguments, "clear") == 0) {
        respond(context, lp0_tracker_clear() == ESP_OK ? "ok" : "err busy");
    } else if (strcmp(arguments, "reports") == 0 || strncmp(arguments, "reports ", 8) == 0) {
        /* The tracker's last messages as it would send them, the newest first: 20, or as many as asked for. */
        static lp0_tracker_report_t reports[LP0_TRACKER_LOG];
        unsigned long wanted = LP0_TRACKER_REPORTS;
        if (arguments[7] == ' ') {
            wanted = strtoul(arguments + 8, NULL, 10);
        }
        const size_t count = lp0_tracker_reports(reports, wanted < LP0_TRACKER_LOG ? wanted : LP0_TRACKER_LOG);
        for (size_t i = 0; i < count; i++) {
            char message[2 * TRACKER_MESSAGE_BYTES + 1];
            format_hex(message, reports[i].message, TRACKER_MESSAGE_BYTES);
            respond(context, "report id=%" PRIu32 " port=%u time=%" PRIu32 " confirmed=%d message=%s", reports[i].id,
                    (unsigned)reports[i].port, reports[i].unix_seconds, (int)reports[i].confirmed, message);
        }
        respond(context, "ok count=%u", (unsigned)count);
    } else {
        respond(context, "err usage tracker get | tracker set name=value ... | tracker start | tracker stop | tracker send | "
                         "tracker reports [count] | tracker clear");
    }
}
#endif

static void on_ble(const context_t *context, const char *arguments)
{
    unsigned minutes = 10;
    if (strcmp(arguments, "off") == 0) {
        transfer_ble_off();
        respond(context, "ok ble=0");
    } else if (strcmp(arguments, "on") == 0 || (sscanf(arguments, "on %u", &minutes) == 1 && minutes > 0 && minutes <= 1440)) {
        respond(context, transfer_ble_on(minutes) == ESP_OK ? "ok ble=1" : "err bluetooth");
    } else if (strcmp(arguments, "get") == 0) {
        respond(context, "ok ble=%d always=%d code=%d", (int)transfer_ble_is_on(), (int)transfer_ble_always(),
                (int)transfer_ble_code_needed());
    } else if (strcmp(arguments, "always on") == 0 || strcmp(arguments, "always off") == 0) {
        const bool always = strcmp(arguments, "always on") == 0;
        respond(context, transfer_ble_set_always(always) == ESP_OK ? "ok always=%d" : "err bluetooth", (int)always);
    } else if (strcmp(arguments, "code on") == 0 || strcmp(arguments, "code off") == 0) {
        const bool needed = strcmp(arguments, "code on") == 0;
        respond(context, transfer_ble_set_code_needed(needed) == ESP_OK ? "ok code=%d" : "err flash", (int)needed);
    } else {
        respond(context, "err usage ble on [minutes] | ble off | ble get | ble always on|off | ble code on|off");
    }
}

/* The GNSS receiver's search for a fix: what it is set to and how it goes (timekeeping.h). */
static void on_gnss(const context_t *context, const char *arguments)
{
    timekeeping_gnss_search_t search;
    timekeeping_gnss_search(&search);
    if (strcmp(arguments, "get") == 0) {
        respond(context,
                "ok always_on=%d cold_s=%u hot_s=%u hot_retries=%u searching=%d kind=%s hot_failures=%u cold_failures=%u"
                " wait_s=%" PRIu32 " battery_low=%d last_s=%ld last_kind=%s",
                (int)timekeeping_gnss_always_on(), (unsigned)search.settings.cold_seconds,
                (unsigned)search.settings.hot_seconds, (unsigned)search.settings.hot_retries, (int)search.searching,
                search.hot ? "hot" : "cold", (unsigned)search.hot_failures, (unsigned)search.cold_failures,
                search.wait_seconds, (int)search.battery_low, search.has_last ? (long)search.last_seconds : -1L,
                !search.has_last ? "none" : search.last_hot ? "hot" : "cold");
    } else if (strncmp(arguments, "set ", 4) == 0) {
        /* "gnss set name=value ...": the settings named are changed, the others stay. */
        gnss_policy_settings_t settings = search.settings;
        bool always_on = timekeeping_gnss_always_on();
        char copy[96];
        snprintf(copy, sizeof(copy), "%s", arguments + 4);
        bool understood = true;
        for (char *token = strtok(copy, " "); token != NULL && understood; token = strtok(NULL, " ")) {
            char *equals = strchr(token, '=');
            char *end = NULL;
            const unsigned long value = equals == NULL ? 0 : strtoul(equals + 1, &end, 10);
            if (equals == NULL || end == equals + 1 || *end != '\0' || value > UINT16_MAX) {
                understood = false;
                break;
            }
            *equals = '\0';
            if (strcmp(token, "cold_s") == 0) {
                settings.cold_seconds = (uint16_t)value;
            } else if (strcmp(token, "hot_s") == 0) {
                settings.hot_seconds = (uint16_t)value;
            } else if (strcmp(token, "hot_retries") == 0 && value <= UINT8_MAX) {
                settings.hot_retries = (uint8_t)value;
            } else if (strcmp(token, "always_on") == 0 && value <= 1) {
                always_on = value == 1;
            } else {
                understood = false;
            }
        }
        if (!understood) {
            respond(context, "err usage gnss set [cold_s=] [hot_s=] [hot_retries=] [always_on=0|1]");
        } else if (!gnss_policy_settings_ok(&settings)) {
            respond(context, "err refused");
        } else if (timekeeping_gnss_set_policy(&settings) != ESP_OK ||
                   (always_on != timekeeping_gnss_always_on() && timekeeping_gnss_set_always_on(always_on) != ESP_OK)) {
            respond(context, "err flash");
        } else {
            respond(context, "ok");
        }
    } else {
        respond(context, "err usage gnss get | gnss set name=value ...");
    }
}

/* The buzzer: on or off for stored frames, and one sound to hear it. */
static void on_sound(const context_t *context, const char *arguments)
{
    if (strcmp(arguments, "test") == 0) {
        ui_beep();
        respond(context, "ok");
    } else if (strcmp(arguments, "on") == 0 || strcmp(arguments, "off") == 0) {
        const bool on = strcmp(arguments, "on") == 0;
        respond(context, ui_set_sound(on) == ESP_OK ? "ok sound=%d" : "err flash", (int)on);
    } else {
        respond(context, "err usage sound on | sound off | sound test");
    }
}

/* Who the station heard since it started, the last one first. */
static void on_heard(const context_t *context, const char *arguments)
{
    if (strcmp(arguments, "clear") == 0) {
        heard_clear();
        respond(context, "ok count=0");
        return;
    }
    if (arguments[0] != '\0') {
        respond(context, "err usage heard | heard clear");
        return;
    }
    static heard_entry_t entries[HEARD_LIST_ENTRIES];
    int64_t now_ms;
    const size_t count = heard_snapshot(entries, &now_ms);
    for (size_t i = 0; i < count; i++) {
        char line[HEARD_LINE_MAX_CHARS];
        if (heard_list_format(&entries[i], now_ms, line, sizeof(line)) > 0) {
            respond(context, "%s", line);
        }
    }
    respond(context, "ok count=%u", (unsigned)count);
}

static void on_diag(const context_t *context)
{
    respond(context, "ok heap_free=%u heap_min=%u reset_reason=%d", (unsigned)esp_get_free_heap_size(),
            (unsigned)esp_get_minimum_free_heap_size(), (int)esp_reset_reason());
}

static void handle_line(char *line, control_reply_t reply, void *arg);

void control_handle_line(char *line, control_reply_t reply, void *arg)
{
    /* The cable and Bluetooth may both bring a line; one is carried out at a time. */
    static SemaphoreHandle_t lock;
    static portMUX_TYPE create = portMUX_INITIALIZER_UNLOCKED;
    if (lock == NULL) {
        SemaphoreHandle_t made = xSemaphoreCreateMutex();
        portENTER_CRITICAL(&create);
        if (lock == NULL) {
            lock = made;
            made = NULL;
        }
        portEXIT_CRITICAL(&create);
        if (made != NULL) {
            vSemaphoreDelete(made);
        }
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    handle_line(line, reply, arg);
    xSemaphoreGive(lock);
}

void control_handle_locked_line(char *line, control_reply_t reply, void *arg, bool (*try_code)(const char *digits))
{
    context_t context = {.reply = reply, .arg = arg};
    if (control_line_parse(line, &context.request) != 0) {
        return;
    }
    if (strncmp(context.request.text, "code ", 5) != 0) {
        respond(&context, "err locked");
    } else {
        respond(&context, try_code(context.request.text + 5) ? "ok" : "err wrong_code");
    }
}

static void handle_line(char *line, control_reply_t reply, void *arg)
{
    context_t context = {.reply = reply, .arg = arg};
    const int parsed = control_line_parse(line, &context.request);
    if (parsed == -1) {
        return;
    }
    if (parsed != 0) {
        /* A damaged framed line: no id to answer to. The host sees no reply and asks again. */
        return;
    }
    const char *text = context.request.text;
    if (strcmp(text, "info") == 0) {
        on_info(&context);
    } else if (strcmp(text, "status") == 0) {
        on_status(&context);
    } else if (strncmp(text, "time ", 5) == 0) {
        on_time(&context, text + 5);
    } else if (strncmp(text, "radio ", 6) == 0) {
        on_radio(&context, text + 6);
    } else if (strcmp(text, "frames") == 0) {
        on_frames(&context, "read");
    } else if (strncmp(text, "frames ", 7) == 0) {
        on_frames(&context, text + 7);
#if CONFIG_STATION_RADIO_TX_ENABLE
    } else if (strncmp(text, "lp0 ", 4) == 0) {
        on_lp0(&context, text + 4);
    } else if (strncmp(text, "tracker ", 8) == 0) {
        on_tracker(&context, text + 8);
#endif
    } else if (strncmp(text, "ota ", 4) == 0) {
        static char reply_text[64];
        respond(&context, "%s", control_ota_command(text + 4, reply_text, sizeof(reply_text)));
    } else if (strncmp(text, "ble ", 4) == 0) {
        on_ble(&context, text + 4);
    } else if (strncmp(text, "sound ", 6) == 0) {
        on_sound(&context, text + 6);
    } else if (strncmp(text, "gnss ", 5) == 0) {
        on_gnss(&context, text + 5);
    } else if (strcmp(text, "heard") == 0) {
        on_heard(&context, "");
    } else if (strncmp(text, "heard ", 6) == 0) {
        on_heard(&context, text + 6);
    } else if (strcmp(text, "diag") == 0) {
        on_diag(&context);
    } else {
        respond(&context, "err unknown_command");
    }
}
