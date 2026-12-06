/*
 * The station's own controls, see ui.h. Not run on a device yet.
 */

#include "ui.h"

#include <stdatomic.h>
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
#include "sdkconfig.h"

#include "board.h"
#include "capture.h"
#include "display.h"
#include "frame_log.h"
#include "lp0_station.h"
#include "radio.h"
#include "screen.h"
#include "timekeeping.h"

static const char *TAG = "ui";

#define POLL_MS              20
#define DEBOUNCE_POLLS       3       /* a button counts after 60 ms */
#define SPLASH_MS            8000    /* the logo stays this long after start */
/* An e-paper refresh takes seconds and flashes. The screen follows changes slowly, and a
   button at once. */
#define REFRESH_MIN_MS       60000
#define BATTERY_EVERY_MS     30000
#define TASK_STACK_BYTES     4096

/* The font: a binary PBM, "P4\n190 90\n" and then one bit per pixel. */
extern const uint8_t font_pbm_start[] asm("_binary_font_10x18_pbm_start");
extern const uint8_t font_pbm_end[] asm("_binary_font_10x18_pbm_end");
static const char FONT_PBM_HEADER[] = "P4\n190 90\n";

static const board_ui_pins_t *s_pins;
static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t s_calibration;
static atomic_uint s_battery_mv;
static atomic_bool s_usb_power;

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

void ui_note_frame(uint32_t address, int16_t rssi_dbm, int8_t snr_db)
{
    portENTER_CRITICAL(&s_last_lock);
    s_last.heard = true;
    s_last.address = address;
    s_last.rssi_dbm = rssi_dbm;
    s_last.snr_db = snr_db;
    portEXIT_CRITICAL(&s_last_lock);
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

/* Button B: the next mode. */
static void next_mode(void)
{
#if CONFIG_STATION_RADIO_TX_ENABLE
    if (lp0_station_active()) {
        lp0_station_end();
        ESP_ERROR_CHECK(radio_set_profile(RADIO_PROFILE_LP1_MONITOR));
        return;
    }
#endif
    radio_profile_id_t current;
    if (radio_profile_by_name(radio_profile()->name, &current) == ESP_OK && current == RADIO_PROFILE_LP1_MONITOR) {
        ESP_ERROR_CHECK(radio_set_profile(RADIO_PROFILE_LP0_DISCOVERY));
        return;
    }
#if CONFIG_STATION_RADIO_TX_ENABLE
    if (lp0_station_provisioned() && lp0_station_begin() == ESP_OK) {
        return;
    }
#endif
    ESP_ERROR_CHECK(radio_set_profile(RADIO_PROFILE_LP1_MONITOR));
}

static void fill_status(screen_status_t *status)
{
    frame_log_info_t log;
    frame_log_info(&log);
    radio_counters_t radio;
    radio_counters(&radio);
    timekeeping_source_t source;
    const int64_t now = timekeeping_now(&source);
    const bool station = station_active();
    const bool lp0 = strcmp(radio_profile()->mode, "lp0") == 0;

    *status = (screen_status_t){
        .mode = station ? "LP0 station" : lp0 ? "LP0 listen" : "LP1 monitor",
        .state = "listening",
        .stored = log.records,
        .log_full = log.free_bytes == 0,
        .heard = radio.frames,
        .battery_mv = ui_battery_mv(),
        .usb_power = ui_usb_power(),
        .unix_seconds = now,
        .time_source = timekeeping_source_name(source),
        .eui = capture_station_eui(),
        .version = esp_app_get_description()->version,
#if CONFIG_STATION_RADIO_TX_ENABLE
        .may_transmit = true,
#endif
    };
#if CONFIG_STATION_RADIO_TX_ENABLE
    if (station) {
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

/* True when the screen would show something else than it does. The clock alone does not count. */
static bool differs(const screen_status_t *a, const screen_status_t *b)
{
    return strcmp(a->mode, b->mode) != 0 || strcmp(a->state, b->state) != 0 || a->stored != b->stored ||
           a->log_full != b->log_full || a->heard != b->heard || a->has_last != b->has_last ||
           a->last_address != b->last_address || a->usb_power != b->usb_power ||
           strcmp(a->time_source, b->time_source) != 0;
}

/* Pressed once, reported once: a button is low while it is held. */
static bool pressed(gpio_num_t pin, uint8_t *count)
{
    if (gpio_get_level(pin) != 0) {
        *count = 0;
        return false;
    }
    if (*count < UINT8_MAX) {
        (*count)++;
    }
    return *count == DEBOUNCE_POLLS;
}

static void ui_task(void *arg)
{
    static uint8_t picture[SCREEN_BYTES];
    static screen_status_t shown, now;
    const uint8_t *font = font_pbm_start + strlen(FONT_PBM_HEADER);
    uint8_t held_a = 0, held_b = 0;
    int64_t last_refresh_ms = 0, last_battery_ms = -BATTERY_EVERY_MS;
    bool display_ok = display_init() == ESP_OK && display_show_logo() == ESP_OK;
    bool first = true;
    if (!display_ok) {
        /* A station without a working display still does its work, and its buttons still work. */
        ESP_LOGE(TAG, "no display; the station continues without it");
    }

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        const int64_t now_ms = esp_timer_get_time() / 1000;
        bool refresh = false;
        if (pressed(s_pins->button_a, &held_a)) {
            ESP_LOGI(TAG, "button A: show the status");
            refresh = true;
        }
        if (pressed(s_pins->button_b, &held_b)) {
            ESP_LOGI(TAG, "button B: next mode");
            next_mode();
            refresh = true;
        }
        if (now_ms - last_battery_ms >= BATTERY_EVERY_MS) {
            last_battery_ms = now_ms;
            measure_power();
        }
        fill_status(&now);
        if (first && now_ms >= SPLASH_MS) {
            refresh = true; /* the logo had its time */
        }
        if (!first && differs(&now, &shown) && now_ms - last_refresh_ms >= REFRESH_MIN_MS) {
            refresh = true;
        }
        if (refresh && display_ok) {
            fill_status(&now); /* after a mode change, what is true now */
            screen_draw_status(&now, font, picture);
            if (display_show(picture) != ESP_OK) {
                ESP_LOGE(TAG, "the display did not take the status screen");
            }
            shown = now;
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
    s_pins = board_ui_pins();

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
