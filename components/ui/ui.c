/*
 * The station's own controls, see ui.h.
 */

#include "ui.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_app_desc.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "sdkconfig.h"

#include "board.h"
#include "capture.h"
#include "display.h"
#include "frame_log.h"
#include "lp0_station.h"
#include "lp0_tracker.h"
#include "menu.h"
#include "radio.h"
#include "screen.h"
#include "timekeeping.h"
#include "transfer_ble.h"

static const char *TAG = "ui";

#define POLL_MS              20
#define DEBOUNCE_POLLS       3       /* a button counts after 60 ms */
#define LONG_PRESS_POLLS     75      /* held for a second and a half */
#define BLUETOOTH_MINUTES    10
#define LIGHT_MS             30000   /* the front light stays on this long after the start and after a press */
#define GNSS_SWITCHED_OFF    "switch off" /* what the status screen says with the GPS switch off */
#define BEEP_MS              80      /* the sound for a stored frame */
#define BEEP_PAUSE_MS        120     /* between two of them */
/* Whether the station sounds is kept in the default settings partition. */
#define NVS_NAMESPACE        "ui"
#define NVS_SOUND            "sound"
#define MENU_IDLE_MS         30000   /* a menu nobody touches goes back to the status */
/* Fast updates leave a faint trace of earlier pictures after a while; a full refresh clears it. */
#define FAST_UPDATES_BEFORE_FULL 20
/* The blue LED: off without Bluetooth, a short flash every two seconds while Bluetooth waits
   for a host, steady with a host that gave the code. A received frame turns it over for a moment. */
#define LED_WAIT_PERIOD_MS   2000
#define LED_WAIT_ON_MS       100
#define LED_FRAME_MS         100
/* The red LED: on the battery, a short flash every five seconds once the battery is low. */
#define LOW_BATTERY_MV       3500    /* about 15 % left */
#define LOW_BATTERY_OVER_MV  3600
#define LED_LOW_PERIOD_MS    5000
#define LED_LOW_ON_MS        100
#define LED_START_BLINKS     3       /* at start, so a restart is seen without the screen */
#define LED_START_BLINK_MS   150
#define SPLASH_MS            8000    /* the logo stays this long after start */
#define IDENTITY_MS          8000    /* and after it the identity screen, before the status */
/* The screen follows changes slowly, and a button at once. */
#define REFRESH_MIN_MS       60000
/* The offload screen follows its numbers faster: a visit is over in seconds. */
#define OFFLOAD_REFRESH_MIN_MS 5000
#define BATTERY_EVERY_MS     30000
#define TASK_STACK_BYTES     4096

/* The font: a binary PBM, "P4\n190 90\n" and then one bit per pixel. */
extern const uint8_t font_pbm_start[] asm("_binary_font_10x18_pbm_start");
extern const uint8_t font_pbm_end[] asm("_binary_font_10x18_pbm_end");
static const char FONT_PBM_HEADER[] = "P4\n190 90\n";
/* The Smart Parks logo of the About screen: a binary PBM of 100 x 100. */
extern const uint8_t small_logo_pbm_start[] asm("_binary_logo_100x100_pbm_start");
extern const uint8_t small_logo_pbm_end[] asm("_binary_logo_100x100_pbm_end");
static const char SMALL_LOGO_PBM_HEADER[] = "P4\n100 100\n";

static const board_ui_pins_t *s_pins;
static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t s_calibration;
static atomic_uint s_battery_mv;
static atomic_bool s_usb_power;
static atomic_uint s_code;          /* the code a Bluetooth host must give */
static atomic_bool s_code_shown;    /* the screen shows the code, not the status */
static atomic_bool s_code_changed;
static atomic_bool s_frame_seen;    /* a frame came in that the blue LED has not shown yet */
static atomic_bool s_sound;         /* the buzzer sounds for every frame the station stores */
static atomic_uint s_beeps_wanted;  /* beeps asked for and not yet given */

/* The last frame heard; written by the task that reads the radio. */
static portMUX_TYPE s_last_lock = portMUX_INITIALIZER_UNLOCKED;
static struct {
    bool heard;
    uint32_t address;
    int16_t rssi_dbm;
    int8_t snr_db;
} s_last;

static bool station_active(void)
{
#if CONFIG_STATION_RADIO_TX_ENABLE
    return lp0_station_active();
#else
    return false;
#endif
}

static bool tracker_active(void)
{
#if CONFIG_STATION_RADIO_TX_ENABLE
    return lp0_tracker_active();
#else
    return false;
#endif
}

/* The mode as the screens name it. */
static const char *mode_name(void)
{
    return tracker_active()                              ? "LP0 tracker"
           : station_active()                            ? "LP0 station"
           : strcmp(radio_profile()->mode, "lp0") == 0   ? "LP0 listen"
                                                         : "LP1 monitor";
}

void ui_note_frame(uint32_t address, int16_t rssi_dbm, int8_t snr_db)
{
    atomic_store(&s_frame_seen, true);
    portENTER_CRITICAL(&s_last_lock);
    s_last.heard = true;
    s_last.address = address;
    s_last.rssi_dbm = rssi_dbm;
    s_last.snr_db = snr_db;
    portEXIT_CRITICAL(&s_last_lock);
}

void ui_show_code(bool show, uint32_t code)
{
    atomic_store(&s_code, code);
    atomic_store(&s_code_shown, show);
    atomic_store(&s_code_changed, true);
}

void ui_note_stored(void)
{
    if (atomic_load(&s_sound)) {
        atomic_fetch_add(&s_beeps_wanted, 1);
    }
}

void ui_beep(void)
{
    atomic_fetch_add(&s_beeps_wanted, 1);
}

bool ui_sound(void)
{
    return atomic_load(&s_sound);
}

esp_err_t ui_set_sound(bool on)
{
    nvs_handle_t nvs;
    ESP_RETURN_ON_ERROR(nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs), TAG, "sound setting");
    esp_err_t err = nvs_set_u8(nvs, NVS_SOUND, on ? 1 : 0);
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    ESP_RETURN_ON_ERROR(err, TAG, "sound setting");
    atomic_store(&s_sound, on);
    return ESP_OK;
}

uint16_t ui_battery_mv(void)
{
    return (uint16_t)atomic_load(&s_battery_mv);
}

bool ui_usb_power(void)
{
    return atomic_load(&s_usb_power);
}

static void measure_power(void)
{
    atomic_store(&s_usb_power, gpio_get_level(s_pins->usb_detect) != 0);
    int raw = 0;
    int pin_mv = 0;
    if (adc_oneshot_read(s_adc, (adc_channel_t)s_pins->battery_adc_channel, &raw) != ESP_OK ||
        adc_cali_raw_to_voltage(s_calibration, raw, &pin_mv) != ESP_OK) {
        atomic_store(&s_battery_mv, 0);
        return;
    }
    atomic_store(&s_battery_mv, (unsigned)(pin_mv * s_pins->battery_divider));
}

/*
 * A picture on the e-paper, without the flash of a full refresh. Only the status screen and
 * the offload screen may get that flash, and only after so many fast updates that the panel
 * needs cleaning: never a step in the menu, the GNSS screen or the Bluetooth code.
 */
static esp_err_t show(const uint8_t *picture, bool may_flash)
{
    static unsigned fast_updates; /* since the last full refresh; the logo at start is one */
    const bool full = may_flash && fast_updates >= FAST_UPDATES_BEFORE_FULL;
    fast_updates = full ? 0 : fast_updates + 1;
    return display_show(picture, full ? DISPLAY_UPDATE_FULL : DISPLAY_UPDATE_FAST);
}

/* What the menu needs to know for its lines. */
static void fill_menu_context(menu_context_t *context)
{
    radio_profile_id_t profile = RADIO_PROFILE_LP1_MONITOR;
    *context = (menu_context_t){
        .mode = radio_profile_by_name(radio_profile()->name, &profile) == ESP_OK && profile == RADIO_PROFILE_LP0_DISCOVERY
                    ? MENU_MODE_LP0
                    : MENU_MODE_LP1,
        .bluetooth = transfer_ble_is_on(),
        .bluetooth_always = transfer_ble_always(),
        .gnss_always_on = timekeeping_gnss_always_on(),
        .sound = ui_sound(),
    };
#if CONFIG_STATION_RADIO_TX_ENABLE
    lp0_station_settings_t settings;
    lp0_station_get_settings(&settings);
    context->may_transmit = true;
    context->station_ready = lp0_station_provisioned();
    context->tracker_ready = lp0_tracker_provisioned();
    context->power_dbm = settings.radio.power_dbm;
    if (lp0_tracker_active()) {
        context->mode = MENU_MODE_TRACKER;
    } else if (lp0_station_active()) {
        context->mode = MENU_MODE_STATION;
    }
#endif
}

static void toggle_bluetooth(void)
{
    /* A station whose Bluetooth is always on (D118) is opened and closed, not switched off. */
    const bool on = transfer_ble_always() ? transfer_ble_is_open() : transfer_ble_is_on();
    ESP_LOGI(TAG, "Bluetooth %s", on ? "off" : "on");
    if (on && transfer_ble_always()) {
        transfer_ble_rest();
    } else if (on) {
        transfer_ble_off();
    } else if (transfer_ble_on(BLUETOOTH_MINUTES) != ESP_OK) {
        ESP_LOGE(TAG, "Bluetooth did not start");
    }
}

/* Carry out what was chosen in the menu. A choice that fails is logged; the screen shows what is. */
static void carry_out(menu_action_t action)
{
    esp_err_t err = ESP_OK;
    switch (action) {
    case MENU_SET_LP1:
    case MENU_SET_LP0:
#if CONFIG_STATION_RADIO_TX_ENABLE
        lp0_tracker_end();
        lp0_station_end();
#endif
        err = radio_set_profile(action == MENU_SET_LP1 ? RADIO_PROFILE_LP1_MONITOR : RADIO_PROFILE_LP0_DISCOVERY);
        break;
#if CONFIG_STATION_RADIO_TX_ENABLE
    case MENU_SET_STATION:
        lp0_tracker_end();
        err = lp0_station_begin();
        break;
    case MENU_SET_TRACKER:
        err = lp0_tracker_begin();
        break;
    case MENU_NEXT_POWER: {
        lp0_station_settings_t settings;
        lp0_station_get_settings(&settings);
        settings.radio.power_dbm = menu_next_power(settings.radio.power_dbm);
        err = lp0_station_set_radio(&settings.radio);
        if (err == ESP_OK && lp0_tracker_active()) {
            err = lp0_tracker_begin(); /* a tracker that is running goes on with the new power */
        }
        break;
    }
    case MENU_TRACKER_SEND:
        err = lp0_tracker_send_now();
        break;
#endif
    case MENU_TOGGLE_BLUETOOTH:
        if (transfer_ble_always() && transfer_ble_is_on()) {
            /* Off is off: the setting that would bring it back goes with it (D118). */
            err = transfer_ble_set_always(false);
            transfer_ble_off();
        } else {
            toggle_bluetooth();
        }
        break;
    case MENU_TOGGLE_GNSS:
        err = timekeeping_gnss_set_always_on(!timekeeping_gnss_always_on());
        break;
    case MENU_TOGGLE_SOUND:
        err = ui_set_sound(!ui_sound());
        if (err == ESP_OK && ui_sound()) {
            ui_beep(); /* so that it is heard what was switched on */
        }
        break;
    default:
        break;
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "the menu's choice %d was not carried out: %s", (int)action, esp_err_to_name(err));
    }
}

/* The page of the menu that is open, on the display. */
static void show_menu(const menu_t *menu, const uint8_t *font, uint8_t *picture)
{
    if (menu->page == MENU_ABOUT) {
        screen_draw_about(small_logo_pbm_start + strlen(SMALL_LOGO_PBM_HEADER), esp_app_get_description()->version, font,
                          picture);
    } else {
        menu_context_t context;
        fill_menu_context(&context);
        menu_line_t lines[MENU_ITEMS_MAX];
        const char *labels[MENU_ITEMS_MAX];
        const char *title;
        const int count = menu_lines(menu, &context, &title, lines);
        for (int i = 0; i < count; i++) {
            labels[i] = lines[i].label;
        }
        screen_draw_menu(title, labels, count, menu->cursor, font, picture);
    }
    if (show(picture, false) != ESP_OK) {
        ESP_LOGE(TAG, "the display did not take the menu");
    }
}

static void fill_status(screen_status_t *status)
{
    frame_log_info_t log;
    frame_log_info(&log);
    radio_counters_t radio;
    radio_counters(&radio);
    timekeeping_source_t source;
    const int64_t now = timekeeping_now(&source);

    /* The GNSS receiver in a few words. */
    static char gnss_text[SCREEN_COLUMNS];
    timekeeping_gnss_t gnss;
    timekeeping_gnss(&gnss);
    switch (gnss.state) {
    case TIMEKEEPING_GNSS_ABSENT:
        snprintf(gnss_text, sizeof(gnss_text), "no receiver");
        break;
    case TIMEKEEPING_GNSS_FIX:
        snprintf(gnss_text, sizeof(gnss_text), "fix %u sat", gnss.satellites);
        break;
    case TIMEKEEPING_GNSS_OFF:
        snprintf(gnss_text, sizeof(gnss_text), GNSS_SWITCHED_OFF);
        break;
    case TIMEKEEPING_GNSS_ASLEEP:
        snprintf(gnss_text, sizeof(gnss_text), "asleep %um", (unsigned)(gnss.state_seconds / 60 % 1000));
        break;
    case TIMEKEEPING_GNSS_LOST:
        snprintf(gnss_text, sizeof(gnss_text), "no fix %um", (unsigned)(gnss.state_seconds / 60 % 1000));
        break;
    case TIMEKEEPING_GNSS_BATTERY:
        snprintf(gnss_text, sizeof(gnss_text), "low battery");
        break;
    default:
        /* The row has 14 columns after its label: no room for a count, which the GNSS screen shows. */
        snprintf(gnss_text, sizeof(gnss_text), "searching");
        break;
    }

    *status = (screen_status_t){
        .mode = mode_name(),
        .state = "listening",
        .stored = log.records,
        .log_full = log.free_bytes == 0,
        .heard = radio.frames,
        .gnss = gnss_text,
        .battery_mv = ui_battery_mv(),
        .usb_power = ui_usb_power(),
        .unix_seconds = now,
        .time_source = timekeeping_source_name(source),
        .bluetooth = transfer_ble_is_on(),
        .eui = capture_station_eui(),
        .version = esp_app_get_description()->version,
#if CONFIG_STATION_RADIO_TX_ENABLE
        .may_transmit = true,
#endif
    };
#if CONFIG_STATION_RADIO_TX_ENABLE
    if (tracker_active()) {
        status->state = lp0_tracker_state();
    } else if (station_active()) {
        status->state = lp0_station_state();
    }
#endif
    portENTER_CRITICAL(&s_last_lock);
    status->has_last = s_last.heard;
    status->last_address = s_last.address;
    status->rssi_dbm = s_last.rssi_dbm;
    status->snr_db = s_last.snr_db;
    portEXIT_CRITICAL(&s_last_lock);
}

/* True when the screen would show something else than it does. The clock and the battery voltage
   alone do not count. */
static char gnss_shown[SCREEN_COLUMNS]; /* the GNSS words on the screen; a status only points at them */

static bool differs(const screen_status_t *a, const screen_status_t *b)
{
    return strcmp(a->mode, b->mode) != 0 || strcmp(a->state, b->state) != 0 || a->stored != b->stored ||
           a->log_full != b->log_full || a->heard != b->heard || a->has_last != b->has_last ||
           a->last_address != b->last_address || a->usb_power != b->usb_power || a->bluetooth != b->bluetooth ||
           strncmp(a->gnss, gnss_shown, 6) != 0 ||
           strcmp(a->time_source, b->time_source) != 0;
}

/* How the receiver is doing, in the words of a person and not of the protocol. */
static const char *gnss_words(timekeeping_gnss_state_t state)
{
    switch (state) {
    case TIMEKEEPING_GNSS_ABSENT:
        return "no receiver";
    case TIMEKEEPING_GNSS_SEARCHING:
        return "searching";
    case TIMEKEEPING_GNSS_FIX:
        return "fix";
    case TIMEKEEPING_GNSS_ASLEEP:
        return "asleep";
    case TIMEKEEPING_GNSS_LOST:
        return "no fix found";
    case TIMEKEEPING_GNSS_OFF:
        return "switched off";
    case TIMEKEEPING_GNSS_BATTERY:
        return "low battery";
    }
    return "-";
}

/* How the GNSS receiver is doing and where the device is, for the GNSS screen. */
static void fill_gnss(screen_gnss_t *shown)
{
    timekeeping_gnss_t gnss;
    timekeeping_gnss(&gnss);
    timekeeping_source_t source;
    *shown = (screen_gnss_t){
        .state = gnss_words(gnss.state),
        .satellites = gnss.satellites,
        .accuracy_m = gnss.accuracy_m,
        .unix_seconds = timekeeping_now(&source),
        .always_on = timekeeping_gnss_always_on(),
    };
    shown->time_source = timekeeping_source_name(source);
    timekeeping_gnss_search_t search;
    timekeeping_gnss_search(&search);
    shown->has_search = search.has_last;
    shown->search_seconds = search.last_seconds;
    shown->search_hot = search.last_hot;
    shown->has_position = timekeeping_position(&shown->latitude_e7, &shown->longitude_e7, &shown->fix_age_seconds);
}

/* Which device this is: a tracker by its device address, every other mode by the station EUI. */
static void fill_identity(screen_identity_t *identity)
{
    *identity = (screen_identity_t){
        .mode = mode_name(),
        .eui = capture_station_eui(),
        .version = esp_app_get_description()->version,
    };
#if CONFIG_STATION_RADIO_TX_ENABLE
    if (tracker_active()) {
        static char tracker_eui[17];
        lp0_tracker_settings_t settings;
        lp0_tracker_get_settings(&settings);
        identity->tracker = true;
        identity->address = (uint32_t)settings.address[0] << 24 | (uint32_t)settings.address[1] << 16 |
                            (uint32_t)settings.address[2] << 8 | settings.address[3];
        for (int i = 0; i < 8; i++) {
            snprintf(tracker_eui + 2 * i, 3, "%02X", settings.eui[i]);
        }
        identity->eui = tracker_eui;
    }
#endif
}

static bool identity_differs(const screen_identity_t *a, const screen_identity_t *b)
{
    return strcmp(a->mode, b->mode) != 0 || a->tracker != b->tracker || a->address != b->address || strcmp(a->eui, b->eui) != 0;
}

/* What the offload screen shows now: a tracker's messages, or a station's frames. */
static void fill_offload(screen_offload_t *offload)
{
    *offload = (screen_offload_t){.tracker = tracker_active()};
#if CONFIG_STATION_RADIO_TX_ENABLE
    if (offload->tracker) {
        lp0_tracker_counts_t counts;
        lp0_tracker_get_counts(&counts);
        offload->number = counts.queued;
        offload->confirmed = counts.stored - counts.queued; /* in the log, so a restart keeps the number */
        offload->next_seconds = counts.next_visit_seconds;
        offload->has_last = counts.last_visit != NULL;
        offload->last_end = counts.last_visit;
        offload->last_age_seconds = counts.last_visit_age_seconds;
    } else {
        frame_log_info_t log;
        frame_log_info(&log);
        lp0_station_offload_t visits;
        lp0_station_get_offload(&visits);
        offload->number = log.records;
        offload->has_last = visits.has_last;
        offload->last_end = visits.last_end;
        offload->last_age_seconds = visits.last_age_seconds;
        offload->last_frames = visits.last_frames;
        offload->last_address = visits.last_address;
        offload->visits = visits.visits;
    }
#endif
}

/* What the log screen shows now: a tracker's reports in flash, or a station's stored frames. */
static void fill_log(screen_log_t *shown)
{
    *shown = (screen_log_t){.tracker = tracker_active()};
#if CONFIG_STATION_RADIO_TX_ENABLE
    /* A time from before the device knew the time says nothing about how long ago it was. */
    enum { A_REAL_TIME = 1700000000 };
    const int64_t now = timekeeping_now(NULL);
    int64_t newest = 0;
    if (shown->tracker) {
        lp0_tracker_counts_t counts;
        lp0_tracker_get_counts(&counts);
        shown->number = counts.stored;
        shown->positions = counts.positions;
        shown->status = counts.stored - counts.positions;
        shown->positions_confirmed = counts.positions - counts.queued_positions;
        shown->status_confirmed = shown->status - (counts.queued - counts.queued_positions);
        shown->waiting = counts.queued;
        shown->full_percent = counts.capacity == 0 ? 0 : (uint32_t)((uint64_t)counts.stored * 100 / counts.capacity);
        newest = counts.newest_seconds;
    } else {
        frame_log_info_t frames;
        frame_log_info(&frames);
        lp0_station_log_t stored;
        lp0_station_get_log(&stored);
        shown->number = frames.records;
        shown->full_percent = frames.used_percent;
        const uint32_t unconfirmed =
            frames.next_sequence > frames.first_unacknowledged ? frames.next_sequence - frames.first_unacknowledged : 0;
        shown->not_taken = unconfirmed < frames.records ? unconfirmed : frames.records;
        shown->trackers = stored.trackers;
        shown->more_trackers = stored.more_trackers;
        newest = stored.has_newest ? stored.newest_seconds : 0;
    }
    shown->has_newest = newest >= A_REAL_TIME && now >= newest;
    shown->newest_age_seconds = shown->has_newest ? now - newest : 0;
#endif
}

/* True when the offload screen would show other numbers than it does. Times alone do not count. */
static bool offload_differs(const screen_offload_t *a, const screen_offload_t *b)
{
    return a->tracker != b->tracker || a->number != b->number || a->has_last != b->has_last ||
           (a->has_last && strcmp(a->last_end, b->last_end) != 0) || a->confirmed != b->confirmed ||
           a->last_frames != b->last_frames || a->last_address != b->last_address || a->visits != b->visits;
}

typedef enum { PRESS_NONE, PRESS_SHORT, PRESS_LONG } press_t;

/* A short press is reported when the button is let go, a long one while it is still held. */
static press_t button_press(gpio_num_t pin, uint8_t *count)
{
    if (gpio_get_level(pin) != 0) {
        const bool was_short = *count >= DEBOUNCE_POLLS && *count < LONG_PRESS_POLLS;
        *count = 0;
        return was_short ? PRESS_SHORT : PRESS_NONE;
    }
    if (*count < UINT8_MAX) {
        (*count)++;
    }
    return *count == LONG_PRESS_POLLS ? PRESS_LONG : PRESS_NONE;
}

static void front_light(bool on)
{
    if (board_front_light(on) != ESP_OK) {
        ESP_LOGE(TAG, "the front light did not switch %s", on ? "on" : "off");
    }
}

/* What the blue LED shows now; see the LED_ values. */
static bool blue_led_wanted(int64_t now_ms, int64_t *frame_until_ms)
{
    bool on = false;
    if (transfer_ble_unlocked()) {
        on = true;
    } else if (transfer_ble_is_open()) {
        /* Not while it only waits to be found (D118): a blink all day costs battery. */
        on = now_ms % LED_WAIT_PERIOD_MS < LED_WAIT_ON_MS;
    }
    if (*frame_until_ms == 0 && atomic_exchange(&s_frame_seen, false)) {
        *frame_until_ms = now_ms + LED_FRAME_MS;
    } else if (*frame_until_ms != 0 && now_ms >= *frame_until_ms) {
        *frame_until_ms = 0;
    }
    if (*frame_until_ms != 0) {
        /* Over the steady light of a connected host a frame shows as a short dark moment. */
        on = !transfer_ble_unlocked();
    }
    return on;
}

static void ui_task(void *arg)
{
    static uint8_t picture[SCREEN_BYTES];
    static screen_status_t shown, now;
    static screen_offload_t offload_shown, offload_now;
    static screen_identity_t identity_shown, identity_now;
    static char identity_eui_shown[17]; /* the EUI on the identity screen; what is shown only points at one */
    /* What button B chose: the status, or one of the screens beside it. */
    enum { VIEW_STATUS, VIEW_OFFLOAD, VIEW_LOG, VIEW_GNSS, VIEW_IDENTITY } view = VIEW_STATUS, view_on_screen = VIEW_STATUS;
    int64_t start_identity_until_ms = -1; /* the identity screen of the start: -1 before it, 0 after it */
    const uint8_t *font = font_pbm_start + strlen(FONT_PBM_HEADER);
    uint8_t held_a = 0, held_b = 0;
    int64_t last_refresh_ms = 0, last_battery_ms = -BATTERY_EVERY_MS, last_second_ms = 0;
    int64_t light_off_ms; /* when the front light goes off again; 0 while it is off */
    int64_t frame_until_ms = 0; /* until when the blue LED shows a received frame; 0 for none */
    bool blue = false, red = false, battery_low = false;
    bool buzzing = false;
    int64_t buzzer_change_ms = 0; /* when the buzzer goes silent, or may sound again */
    menu_t menu = {.page = MENU_CLOSED};
    int64_t menu_until_ms = 0; /* when a menu nobody touches closes */
    /* The light is on from the start, so that in the dark it shows the device came on (D117). */
    front_light(true);
    for (int i = 0; i < 2 * LED_START_BLINKS; i++) {
        if (board_blue_led(i % 2 == 0) != ESP_OK) {
            ESP_LOGE(TAG, "the blue LED did not switch");
        }
        vTaskDelay(pdMS_TO_TICKS(LED_START_BLINK_MS));
    }
    bool display_ok = display_init() == ESP_OK && display_show_logo() == ESP_OK;
    bool first = true;
    light_off_ms = esp_timer_get_time() / 1000 + LIGHT_MS;
    if (!display_ok) {
        /* A station without a working display still does its work, and its buttons still work. */
        ESP_LOGE(TAG, "no display; the station continues without it");
    }

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        const int64_t now_ms = esp_timer_get_time() / 1000;
        bool refresh = false;
        bool refresh_if_stale = false; /* a look at the screen: no flash when it is up to date */
        bool menu_changed = false; /* the menu's page must be drawn */
        const press_t press_a = button_press(s_pins->button_a, &held_a);
        const press_t press_b = button_press(s_pins->button_b, &held_b);
        if (press_a != PRESS_NONE || press_b != PRESS_NONE) {
            /* Every press lights the screen. */
            if (light_off_ms == 0) {
                front_light(true);
            }
            light_off_ms = now_ms + LIGHT_MS;
            menu_until_ms = now_ms + MENU_IDLE_MS;
        }
        if (menu.page != MENU_CLOSED) {
            /* In the menu button A goes to the next line and button B chooses it. */
            menu_context_t context;
            fill_menu_context(&context);
            /* The page is drawn again only when a press changed something on it. */
            const menu_t before = menu;
            if (press_a == PRESS_SHORT) {
                const menu_action_t action = menu_next(&menu, &context);
                carry_out(action);
                menu_changed = action != MENU_NOTHING || menu.page != before.page || menu.cursor != before.cursor;
            } else if (press_b == PRESS_SHORT) {
                const menu_action_t action = menu_choose(&menu, &context);
                ESP_LOGI(TAG, "menu: choice %d", (int)action);
                carry_out(action);
                menu_changed = action != MENU_NOTHING || menu.page != before.page || menu.cursor != before.cursor;
            } else if (now_ms >= menu_until_ms) {
                menu_close(&menu);
                menu_changed = true;
            }
            if (menu_changed && menu.page == MENU_CLOSED) {
                refresh = true; /* back on the status screen */
            }
        } else if (press_a == PRESS_SHORT) {
            ESP_LOGI(TAG, "button A: the light on, and the screen drawn again if it is out of date");
            refresh_if_stale = true;
        } else if (press_a == PRESS_LONG) {
            ESP_LOGI(TAG, "button A held: Bluetooth");
            toggle_bluetooth();
            refresh = true;
        } else if (press_b != PRESS_NONE && atomic_load(&s_code_shown)) {
            /* The code is put away as it came, with what it stands for: Bluetooth open to a new host. */
            ESP_LOGI(TAG, "button B: the code away");
            toggle_bluetooth();
            refresh = true;
        } else if (press_b == PRESS_SHORT) {
            /* The next screen: status, offload and log in the modes that have them, GNSS, identity, and round again. */
            static const char *const NAMES[] = {"status", "offload", "log", "GNSS", "identity"};
            const bool has_offload = station_active() || tracker_active();
            view = view == VIEW_STATUS ? (has_offload ? VIEW_OFFLOAD : VIEW_GNSS)
                   : view == VIEW_OFFLOAD ? VIEW_LOG
                   : view == VIEW_LOG     ? VIEW_GNSS
                   : view == VIEW_GNSS    ? VIEW_IDENTITY
                                          : VIEW_STATUS;
            ESP_LOGI(TAG, "button B: the %s screen", NAMES[view]);
            refresh = true;
        } else if (press_b == PRESS_LONG) {
            ESP_LOGI(TAG, "button B held: the menu");
            menu_open(&menu);
            menu_changed = true;
        }
        /* A screen refresh takes this task for two seconds: the LED stands still meanwhile. */
        if (blue_led_wanted(now_ms, &frame_until_ms) != blue) {
            blue = !blue;
            if (board_blue_led(blue) != ESP_OK) {
                ESP_LOGE(TAG, "the blue LED did not switch %s", blue ? "on" : "off");
            }
        }
        /* Low is below one voltage and over at a higher one, so the LED does not come and go. */
        const unsigned battery_mv = ui_battery_mv();
        if (ui_usb_power() || battery_mv == 0 || battery_mv >= LOW_BATTERY_OVER_MV) {
            battery_low = false;
        } else if (battery_mv < LOW_BATTERY_MV) {
            battery_low = true;
        }
        if ((battery_low && now_ms % LED_LOW_PERIOD_MS < LED_LOW_ON_MS) != red) {
            red = !red;
            if (board_red_led(red) != ESP_OK) {
                ESP_LOGE(TAG, "the red LED did not switch %s", red ? "on" : "off");
            }
        }
        /* One short sound for each frame the station stored, with a pause between two. */
        if (now_ms >= buzzer_change_ms && (buzzing || atomic_load(&s_beeps_wanted) > 0)) {
            if (!buzzing) {
                atomic_fetch_sub(&s_beeps_wanted, 1);
            }
            buzzing = !buzzing;
            if (board_buzzer(buzzing) != ESP_OK) {
                ESP_LOGE(TAG, "the buzzer did not switch %s", buzzing ? "on" : "off");
            }
            buzzer_change_ms = now_ms + (buzzing ? BEEP_MS : BEEP_PAUSE_MS);
        }
        if (light_off_ms != 0 && now_ms >= light_off_ms) {
            front_light(false);
            light_off_ms = 0;
        }
        if (now_ms - last_second_ms >= 1000) {
            last_second_ms = now_ms;
            transfer_ble_tick();
        }
        /* The Bluetooth code goes on the screen at once, and stays until a host has given it
           or Bluetooth is off. */
        if (atomic_exchange(&s_code_changed, false)) {
            if (atomic_load(&s_code_shown) && display_ok) {
                menu_close(&menu); /* the code takes the screen */
                char digits[SCREEN_CODE_DIGITS_MAX + 8];
                snprintf(digits, sizeof(digits), "%04u", (unsigned)atomic_load(&s_code));
                screen_draw_code(digits, font, picture);
                if (show(picture, false) != ESP_OK) {
                    ESP_LOGE(TAG, "the display did not take the Bluetooth code");
                }
                last_refresh_ms = esp_timer_get_time() / 1000;
                continue;
            }
            refresh = true;
        }
        if (now_ms - last_battery_ms >= BATTERY_EVERY_MS) {
            last_battery_ms = now_ms;
            measure_power();
        }
        if (atomic_load(&s_code_shown) && display_ok) {
            continue; /* the code keeps the screen */
        }
        if (menu.page != MENU_CLOSED) {
            /* The menu keeps the screen until it is left. */
            if (menu_changed && display_ok) {
                show_menu(&menu, font, picture);
                last_refresh_ms = esp_timer_get_time() / 1000;
            }
            continue;
        }
        /* At start, after the logo: which device this is, for a while or until a button, then the status. */
        if (first && start_identity_until_ms != 0 && now_ms >= SPLASH_MS) {
            if (start_identity_until_ms < 0) {
                start_identity_until_ms = now_ms + IDENTITY_MS;
                if (display_ok) {
                    fill_identity(&identity_now);
                    screen_draw_identity(&identity_now, font, picture);
                    if (show(picture, false) != ESP_OK) {
                        ESP_LOGE(TAG, "the display did not take the identity screen");
                    }
                }
            }
            if (now_ms < start_identity_until_ms && press_a == PRESS_NONE && press_b == PRESS_NONE) {
                continue;
            }
            start_identity_until_ms = 0;
        }
        if ((view == VIEW_OFFLOAD || view == VIEW_LOG) && !(station_active() || tracker_active())) {
            view = VIEW_STATUS; /* the mode has no offload and no log any more */
        }
        if (view != VIEW_STATUS) {
            bool draw = refresh || view_on_screen != view;
            if (view == VIEW_OFFLOAD) {
                /* At once after a button, and when its numbers change. */
                fill_offload(&offload_now);
                draw = draw || refresh_if_stale ||
                       (offload_differs(&offload_now, &offload_shown) && now_ms - last_refresh_ms >= OFFLOAD_REFRESH_MIN_MS);
                if (draw && display_ok) {
                    screen_draw_offload(&offload_now, font, picture);
                    if (show(picture, true) != ESP_OK) {
                        ESP_LOGE(TAG, "the display did not take the offload screen");
                    }
                }
                if (draw) {
                    offload_shown = offload_now;
                }
            } else if (view == VIEW_LOG) {
                /* As it is at the press that asked for it; button A draws it again. */
                draw = draw || refresh_if_stale;
                if (draw && display_ok) {
                    screen_log_t log;
                    fill_log(&log);
                    screen_draw_log(&log, font, picture);
                    if (show(picture, false) != ESP_OK) {
                        ESP_LOGE(TAG, "the display did not take the log screen");
                    }
                }
            } else if (view == VIEW_GNSS) {
                /* As it is at the press that asked for it; button A draws it again. */
                draw = draw || refresh_if_stale;
                if (draw && display_ok) {
                    screen_gnss_t gnss;
                    fill_gnss(&gnss);
                    screen_draw_gnss(&gnss, font, picture);
                    if (show(picture, false) != ESP_OK) {
                        ESP_LOGE(TAG, "the display did not take the GNSS screen");
                    }
                }
            } else {
                fill_identity(&identity_now);
                draw = draw || identity_differs(&identity_now, &identity_shown);
                if (draw && display_ok) {
                    screen_draw_identity(&identity_now, font, picture);
                    if (show(picture, false) != ESP_OK) {
                        ESP_LOGE(TAG, "the display did not take the identity screen");
                    }
                }
                if (draw) {
                    identity_shown = identity_now;
                    snprintf(identity_eui_shown, sizeof(identity_eui_shown), "%s", identity_now.eui);
                    identity_shown.eui = identity_eui_shown;
                }
            }
            if (draw) {
                view_on_screen = view;
                last_refresh_ms = esp_timer_get_time() / 1000;
            }
            continue;
        }
        if (view_on_screen != VIEW_STATUS) {
            view_on_screen = VIEW_STATUS;
            refresh = true; /* back on the status screen */
        }
        fill_status(&now);
        if (first && now_ms >= SPLASH_MS) {
            refresh = true; /* the logo had its time */
        }
        if (refresh_if_stale && (first || differs(&now, &shown))) {
            refresh = true;
        }
        if (!first && differs(&now, &shown) && now_ms - last_refresh_ms >= REFRESH_MIN_MS) {
            refresh = true;
        }
        if (!first && strcmp(now.mode, shown.mode) != 0) {
            refresh = true; /* a mode someone chose, at the station or from a host, shows at once */
        }
        if (!first && (strcmp(now.gnss, GNSS_SWITCHED_OFF) == 0) != (strcmp(gnss_shown, GNSS_SWITCHED_OFF) == 0)) {
            refresh = true; /* and so does the GPS switch, which someone just moved */
        }
        if (refresh && display_ok) {
            fill_status(&now); /* after a mode change, what is true now */
            screen_draw_status(&now, font, picture);
            if (show(picture, true) != ESP_OK) {
                ESP_LOGE(TAG, "the display did not take the status screen");
            }
            shown = now;
            snprintf(gnss_shown, sizeof(gnss_shown), "%s", now.gnss);
            first = false;
            last_refresh_ms = esp_timer_get_time() / 1000;
        }
    }
}

esp_err_t ui_start(void)
{
    ESP_RETURN_ON_FALSE((size_t)(font_pbm_end - font_pbm_start) == strlen(FONT_PBM_HEADER) + SCREEN_FONT_BYTES &&
                            memcmp(font_pbm_start, FONT_PBM_HEADER, strlen(FONT_PBM_HEADER)) == 0,
                        ESP_ERR_INVALID_SIZE, TAG, "the embedded font is not the 190 x 90 binary PBM");
    ESP_RETURN_ON_FALSE((size_t)(small_logo_pbm_end - small_logo_pbm_start) == strlen(SMALL_LOGO_PBM_HEADER) + SCREEN_LOGO_BYTES &&
                            memcmp(small_logo_pbm_start, SMALL_LOGO_PBM_HEADER, strlen(SMALL_LOGO_PBM_HEADER)) == 0,
                        ESP_ERR_INVALID_SIZE, TAG, "the embedded small logo is not the 100 x 100 binary PBM");
    s_pins = board_ui_pins();
    /* The sound setting from before the restart; without one the station is silent. */
    nvs_handle_t nvs;
    uint8_t sound = 0;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) == ESP_OK) {
        if (nvs_get_u8(nvs, NVS_SOUND, &sound) != ESP_OK) {
            sound = 0;
        }
        nvs_close(nvs);
    }
    atomic_store(&s_sound, sound != 0);

    const gpio_config_t buttons = {
        .pin_bit_mask = (1ULL << s_pins->button_a) | (1ULL << s_pins->button_b),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&buttons), TAG, "buttons");
    const gpio_config_t usb = {
        .pin_bit_mask = 1ULL << s_pins->usb_detect,
        .mode = GPIO_MODE_INPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&usb), TAG, "USB power sense");

    const adc_oneshot_unit_init_cfg_t unit = {.unit_id = ADC_UNIT_1};
    ESP_RETURN_ON_ERROR(adc_oneshot_new_unit(&unit, &s_adc), TAG, "ADC");
    const adc_oneshot_chan_cfg_t channel = {.atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT};
    ESP_RETURN_ON_ERROR(adc_oneshot_config_channel(s_adc, (adc_channel_t)s_pins->battery_adc_channel, &channel), TAG,
                        "battery channel");
    const adc_cali_curve_fitting_config_t calibration = {
        .unit_id = ADC_UNIT_1,
        .chan = (adc_channel_t)s_pins->battery_adc_channel,
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    ESP_RETURN_ON_ERROR(adc_cali_create_scheme_curve_fitting(&calibration, &s_calibration), TAG, "ADC calibration");

    /* The lowest priority: an e-paper refresh takes seconds and the radio never waits for it. */
    ESP_RETURN_ON_FALSE(xTaskCreate(ui_task, "ui", TASK_STACK_BYTES, NULL, tskIDLE_PRIORITY + 1, NULL) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "task");
    return ESP_OK;
}
