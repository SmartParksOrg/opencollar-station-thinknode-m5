/*
 * What time it is, see timekeeping.h.
 */

#include "timekeeping.h"

#include <stdatomic.h>
#include <string.h>

#include "driver/i2c_master.h"
#include "driver/uart.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"

#include "board.h"
#include "gnss_policy.h"
#include "time_formats.h"

static const char *TAG = "time";

#define PCF8563_REG_SECONDS  0x02
#define I2C_TIMEOUT_MS       100
#define GNSS_UART            UART_NUM_1
#define GNSS_LINE_MAX        128
#define GNSS_TRY_MS          4000   /* how long to listen at one speed for a good sentence */
#define GNSS_TIME_EVERY_S    600    /* the clock is corrected from GNSS this often */
#define GNSS_TASK_STACK      4096
#define GNSS_SLEEP_S          1800   /* after a search the receiver sleeps this long, unless someone asks for a fix */
#define GNSS_FIX_GONE_S       30     /* a receiver that stays awake has lost its fix after this long without one */
#define GNSS_SILENT_S         15     /* a receiver that says nothing for this long is switched off, or gone */
/* Whether the receiver stays awake is kept in the default settings partition. */
#define NVS_NAMESPACE         "gnss"
#define NVS_ALWAYS_ON         "always_on"
#define NVS_POLICY            "policy"

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static i2c_master_dev_handle_t s_rtc;
static struct {
    timekeeping_gnss_state_t state;
    int64_t since_uptime_s;
    uint8_t satellites;
    uint16_t hdop_tenths;
} s_gnss;

static atomic_bool s_always_on;      /* the receiver does not sleep after a fix */
static TaskHandle_t s_gnss_task;
/* When the receiver searches and for how long (gnss_policy.h); under s_lock. */
static gnss_policy_settings_t s_settings;
static gnss_policy_t s_policy;
static struct {
    bool known;
    uint32_t seconds;
    bool hot;
} s_last_search; /* the last search that ended in a fix */
static uint16_t (*s_battery_mv)(void);
static bool (*s_usb_power)(void);

static int64_t uptime_seconds(void)
{
    return esp_timer_get_time() / 1000000;
}

static timekeeping_gnss_state_t timekeeping_gnss_state(void)
{
    portENTER_CRITICAL(&s_lock);
    const timekeeping_gnss_state_t state = s_gnss.state;
    portEXIT_CRITICAL(&s_lock);
    return state;
}

static void gnss_state(timekeeping_gnss_state_t state)
{
    portENTER_CRITICAL(&s_lock);
    if (s_gnss.state != state) {
        s_gnss.state = state;
        s_gnss.since_uptime_s = esp_timer_get_time() / 1000000;
    }
    portEXIT_CRITICAL(&s_lock);
}
static struct {
    bool known;
    int32_t latitude_e7;
    int32_t longitude_e7;
    int64_t at_uptime_s;
} s_position;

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
    /* A better time than the clock chip had is kept there for the next start. */
    if (taken && source != TIMEKEEPING_RTC && s_rtc != NULL) {
        uint8_t frame[1 + PCF8563_TIME_BYTES] = {PCF8563_REG_SECONDS};
        pcf8563_encode(unix_seconds, frame + 1);
        if (i2c_master_transmit(s_rtc, frame, sizeof(frame), I2C_TIMEOUT_MS) != ESP_OK) {
            ESP_LOGW(TAG, "the clock chip did not take the time");
        }
    }
    return taken;
}

/* ---- the clock chip ---- */

static void rtc_start(void)
{
    const board_rtc_bus_t *pins = board_rtc_bus();
    const i2c_master_bus_config_t bus_config = {
        .i2c_port = pins->i2c_port,
        .sda_io_num = pins->sda,
        .scl_io_num = pins->scl,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    const i2c_device_config_t device_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = pins->address,
        .scl_speed_hz = 100000,
    };
    i2c_master_bus_handle_t bus;
    i2c_master_dev_handle_t device;
    if (i2c_new_master_bus(&bus_config, &bus) != ESP_OK || i2c_master_probe(bus, pins->address, I2C_TIMEOUT_MS) != ESP_OK ||
        i2c_master_bus_add_device(bus, &device_config, &device) != ESP_OK) {
        ESP_LOGW(TAG, "no clock chip at 0x%02x; the time will not survive a restart", pins->address);
        return;
    }
    const uint8_t first = PCF8563_REG_SECONDS;
    uint8_t registers[PCF8563_TIME_BYTES];
    int64_t unix_seconds = 0;
    if (i2c_master_transmit_receive(device, &first, 1, registers, sizeof(registers), I2C_TIMEOUT_MS) == ESP_OK &&
        pcf8563_decode(registers, &unix_seconds) && timekeeping_set(unix_seconds, TIMEKEEPING_RTC)) {
        ESP_LOGI(TAG, "the clock chip gives the time: %lld", (long long)unix_seconds);
    } else {
        ESP_LOGW(TAG, "the clock chip holds no valid time yet");
    }
    s_rtc = device; /* from here a better time is written to it */
}

/* ---- GNSS ---- */

/* One line from the receiver, without its end. Returns false when none came in time. */
static bool gnss_read_line(char *line, TickType_t wait)
{
    size_t length = 0;
    const TickType_t deadline = xTaskGetTickCount() + wait;
    while (xTaskGetTickCount() < deadline) {
        uint8_t byte;
        if (uart_read_bytes(GNSS_UART, &byte, 1, pdMS_TO_TICKS(100)) != 1) {
            continue;
        }
        if (byte == '\n' || byte == '\r') {
            if (length > 0) {
                line[length] = '\0';
                return true;
            }
        } else if (byte == '$' || length >= GNSS_LINE_MAX - 1) {
            line[0] = (char)byte; /* a sentence starts here; what came before was noise */
            length = 1;
        } else if (length > 0) {
            line[length++] = (char)byte;
        }
    }
    return false;
}

/*
 * The GPS switch on the case. While it is off the receiver sleeps and the task waits here.
 * Returns true when the switch was off: the receiver has just been woken and starts afresh.
 */
static bool gnss_wait_while_switched_off(void)
{
    if (board_gnss_switch_on()) {
        return false;
    }
    ESP_LOGI(TAG, "the GPS switch is off: the GNSS receiver sleeps");
    gnss_state(TIMEKEEPING_GNSS_OFF);
    portENTER_CRITICAL(&s_lock);
    s_gnss.satellites = 0;
    s_gnss.hdop_tenths = 0;
    portEXIT_CRITICAL(&s_lock);
    board_gnss_sleep(true);
    while (!board_gnss_switch_on()) {
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    ESP_LOGI(TAG, "the GPS switch is on: the GNSS receiver wakes");
    board_gnss_sleep(false);
    uart_flush_input(GNSS_UART);
    return true;
}

/* A search begins: for a hot or a cold fix, with the time that goes with it. */
static void gnss_begin_search(void)
{
    portENTER_CRITICAL(&s_lock);
    const uint32_t seconds = gnss_policy_begin(&s_policy, &s_settings, uptime_seconds());
    const bool hot = s_policy.hot;
    portEXIT_CRITICAL(&s_lock);
    gnss_state(TIMEKEEPING_GNSS_SEARCHING);
    ESP_LOGI(TAG, "GNSS: looking for a %s fix, for %lu s at most", hot ? "hot" : "cold", (unsigned long)seconds);
}

static bool gnss_battery_allows(void)
{
    const uint16_t battery_mv = s_battery_mv != NULL ? s_battery_mv() : 0;
    const bool usb_power = s_usb_power != NULL && s_usb_power();
    portENTER_CRITICAL(&s_lock);
    const bool allows = gnss_policy_battery_allows(&s_policy, battery_mv, usb_power);
    portEXIT_CRITICAL(&s_lock);
    return allows;
}

static void gnss_forget_satellites(void)
{
    portENTER_CRITICAL(&s_lock);
    s_gnss.satellites = 0;
    s_gnss.hdop_tenths = 0;
    portEXIT_CRITICAL(&s_lock);
}

/*
 * The receiver sleeps: half an hour, or longer while cold fixes that failed make it wait;
 * until someone asks for a fix or sets it to stay awake; or until the GPS switch goes off.
 * It is awake again when this returns.
 */
static void gnss_sleep(timekeeping_gnss_state_t state)
{
    gnss_state(state);
    board_gnss_sleep(true);
    ulTaskNotifyTake(pdTRUE, 0); /* what was asked for before now has been answered */
    portENTER_CRITICAL(&s_lock);
    const int64_t not_before_s = s_policy.not_before_s;
    portEXIT_CRITICAL(&s_lock);
    int64_t until_s = uptime_seconds() + GNSS_SLEEP_S;
    if (not_before_s > until_s) {
        until_s = not_before_s;
    }
    while (uptime_seconds() < until_s && board_gnss_switch_on()) {
        if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000)) != 0) {
            break;
        }
    }
    board_gnss_sleep(false);
    uart_flush_input(GNSS_UART);
}

static void gnss_task(void *arg)
{
    static const int SPEEDS[] = {9600, 115200};
    static char line[GNSS_LINE_MAX];
    /* The two receivers the board comes with talk at different speeds: find the one in use. */
    int speed = 0;
    for (int attempt = 0; speed == 0; attempt++) {
        gnss_wait_while_switched_off();
        const int candidate = SPEEDS[attempt % 2];
        uart_set_baudrate(GNSS_UART, (uint32_t)candidate);
        uart_flush_input(GNSS_UART);
        const TickType_t until = xTaskGetTickCount() + pdMS_TO_TICKS(GNSS_TRY_MS);
        while (speed == 0 && xTaskGetTickCount() < until) {
            if (gnss_read_line(line, pdMS_TO_TICKS(500)) && nmea_checksum_ok(line)) {
                speed = candidate;
            }
        }
        if (speed == 0 && attempt == 5) {
            ESP_LOGW(TAG, "no GNSS receiver heard; still trying, the station works without it");
        }
    }
    ESP_LOGI(TAG, "GNSS receiver heard at %d baud", speed);
    gnss_begin_search();

    int64_t last_time_set_s = -GNSS_TIME_EVERY_S;
    int64_t last_fix_s = 0;
    int64_t last_heard_s = uptime_seconds();
    bool had_fix = false;
    for (;;) {
        gnss_fix_t fix;
        gnss_quality_t quality;
        if (gnss_wait_while_switched_off()) {
            gnss_begin_search();
            last_heard_s = uptime_seconds();
        }
        /* The receiver is the hungriest part after the processor: a battery that is nearly
           empty keeps its charge for the frames and messages that are stored. */
        if (!gnss_battery_allows()) {
            ESP_LOGW(TAG, "the battery is low: the GNSS receiver sleeps until it is charged");
            gnss_state(TIMEKEEPING_GNSS_BATTERY);
            gnss_forget_satellites();
            board_gnss_sleep(true);
            while (!gnss_battery_allows() && board_gnss_switch_on()) {
                vTaskDelay(pdMS_TO_TICKS(1000));
            }
            board_gnss_sleep(false);
            uart_flush_input(GNSS_UART);
            gnss_begin_search();
            last_heard_s = uptime_seconds();
            continue;
        }
        /* A second at a time, so the switch is followed promptly. */
        const bool heard = gnss_read_line(line, pdMS_TO_TICKS(1000)) && nmea_checksum_ok(line);
        /* A receiver that falls silent is shown as absent, and searches again when it talks. */
        if (heard) {
            last_heard_s = uptime_seconds();
            if (timekeeping_gnss_state() == TIMEKEEPING_GNSS_ABSENT) {
                ESP_LOGI(TAG, "the GNSS receiver talks again");
                gnss_begin_search();
            }
        } else if (uptime_seconds() - last_heard_s >= GNSS_SILENT_S &&
                   timekeeping_gnss_state() != TIMEKEEPING_GNSS_ABSENT) {
            ESP_LOGW(TAG, "the GNSS receiver is silent: switched off?");
            gnss_state(TIMEKEEPING_GNSS_ABSENT);
            gnss_forget_satellites();
            continue;
        }
        if (timekeeping_gnss_state() == TIMEKEEPING_GNSS_ABSENT) {
            continue; /* nothing to wait for or to put to sleep */
        }
        if (heard && nmea_parse_gga(line, &quality)) {
            /* How many satellites it uses and how precise it is: the sign of a working antenna. */
            portENTER_CRITICAL(&s_lock);
            s_gnss.satellites = quality.satellites;
            s_gnss.hdop_tenths = quality.hdop_tenths;
            portEXIT_CRITICAL(&s_lock);
            continue;
        }
        const bool fixed = heard && nmea_parse_rmc(line, &fix) && fix.valid;
        const int64_t now_s = uptime_seconds();
        const bool always_on = atomic_load(&s_always_on);
        if (fixed) {
            portENTER_CRITICAL(&s_lock);
            const bool searched = s_policy.searching;
            const bool hot = s_policy.hot;
            const uint32_t took = gnss_policy_fix(&s_policy, now_s);
            if (searched) {
                s_last_search.known = true;
                s_last_search.seconds = took;
                s_last_search.hot = hot;
            }
            s_position.known = true;
            s_position.latitude_e7 = fix.latitude_e7;
            s_position.longitude_e7 = fix.longitude_e7;
            s_position.at_uptime_s = now_s;
            portEXIT_CRITICAL(&s_lock);
            if (searched) {
                ESP_LOGI(TAG, "GNSS: a %s fix after %lu s", hot ? "hot" : "cold", (unsigned long)took);
            }
            had_fix = true;
            last_fix_s = now_s;
            gnss_state(TIMEKEEPING_GNSS_FIX);
            if ((!always_on || now_s - last_time_set_s >= GNSS_TIME_EVERY_S) &&
                timekeeping_set(fix.unix_seconds, TIMEKEEPING_GNSS)) {
                if (last_time_set_s < 0) {
                    ESP_LOGI(TAG, "GNSS gives the time: %lld", (long long)fix.unix_seconds);
                }
                last_time_set_s = now_s;
            }
            /* It knows the time and where it is: it sleeps, unless it is set to stay awake. */
            if (!always_on) {
                gnss_sleep(TIMEKEEPING_GNSS_ASLEEP);
                gnss_begin_search();
                last_heard_s = uptime_seconds(); /* it was asleep, not silent */
            }
            continue;
        }
        if (always_on) {
            /* A receiver that stays awake and finds no fix any more says so. */
            if (had_fix && timekeeping_gnss_state() == TIMEKEEPING_GNSS_FIX && now_s - last_fix_s >= GNSS_FIX_GONE_S) {
                gnss_state(TIMEKEEPING_GNSS_SEARCHING);
            }
            continue;
        }
        portENTER_CRITICAL(&s_lock);
        const bool searching = s_policy.searching;
        const bool timed_out = gnss_policy_timed_out(&s_policy, &s_settings, now_s);
        const bool hot = s_policy.hot;
        if (timed_out) {
            gnss_policy_failed(&s_policy, now_s);
        }
        const unsigned hot_failures = s_policy.hot_failures, cold_failures = s_policy.cold_failures;
        const int64_t wait_s = s_policy.not_before_s - now_s;
        portEXIT_CRITICAL(&s_lock);
        if (timed_out) {
            ESP_LOGW(TAG, "GNSS: no %s fix in its time (%u hot and %u cold in a row); the next search waits %lld s at least",
                     hot ? "hot" : "cold", hot_failures, cold_failures, (long long)(wait_s > 0 ? wait_s : 0));
            gnss_forget_satellites();
            gnss_sleep(TIMEKEEPING_GNSS_LOST);
            gnss_begin_search();
            last_heard_s = uptime_seconds();
        } else if (!searching) {
            gnss_begin_search(); /* it was set to stay awake, and is not any more */
        }
    }
}

static void gnss_start(void)
{
    board_gnss_uart_t pins;
    const uart_config_t config = {
        .baud_rate = 9600,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    if (board_gnss_power_on(&pins) != ESP_OK || uart_driver_install(GNSS_UART, 1024, 0, 0, NULL, 0) != ESP_OK ||
        uart_param_config(GNSS_UART, &config) != ESP_OK ||
        uart_set_pin(GNSS_UART, pins.tx, pins.rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK ||
        xTaskCreate(gnss_task, "gnss", GNSS_TASK_STACK, NULL, tskIDLE_PRIORITY + 1, &s_gnss_task) != pdPASS) {
        ESP_LOGW(TAG, "GNSS could not be started; the station works without it");
    }
}

uint32_t timekeeping_gnss_request_fix(void)
{
    if (s_gnss_task == NULL) {
        return 0;
    }
    const int64_t now_s = uptime_seconds();
    portENTER_CRITICAL(&s_lock);
    const timekeeping_gnss_state_t state = s_gnss.state;
    const gnss_policy_t policy = s_policy;
    const gnss_policy_settings_t settings = s_settings;
    portEXIT_CRITICAL(&s_lock);
    if (state == TIMEKEEPING_GNSS_ABSENT || state == TIMEKEEPING_GNSS_OFF || state == TIMEKEEPING_GNSS_BATTERY) {
        return 0;
    }
    if (atomic_load(&s_always_on)) {
        return settings.hot_seconds; /* awake: a fix comes every second, when there is one */
    }
    if (policy.searching) {
        const int64_t left = (policy.hot ? settings.hot_seconds : settings.cold_seconds) - (now_s - policy.since_s);
        return left > 0 ? (uint32_t)left : 1;
    }
    if (!gnss_policy_may_begin(&policy, now_s)) {
        return 0;
    }
    xTaskNotifyGive(s_gnss_task);
    return gnss_policy_next_seconds(&policy, &settings, now_s);
}

void timekeeping_gnss_search(timekeeping_gnss_search_t *search)
{
    const int64_t now_s = uptime_seconds();
    portENTER_CRITICAL(&s_lock);
    *search = (timekeeping_gnss_search_t){
        .settings = s_settings,
        .searching = s_policy.searching,
        .hot = s_policy.searching ? s_policy.hot : gnss_policy_next_is_hot(&s_policy, &s_settings, now_s),
        .hot_failures = s_policy.hot_failures,
        .cold_failures = s_policy.cold_failures,
        .wait_seconds = s_policy.not_before_s > now_s ? (uint32_t)(s_policy.not_before_s - now_s) : 0,
        .battery_low = s_policy.battery_low,
        .has_last = s_last_search.known,
        .last_seconds = s_last_search.seconds,
        .last_hot = s_last_search.hot,
    };
    portEXIT_CRITICAL(&s_lock);
}

esp_err_t timekeeping_gnss_set_policy(const gnss_policy_settings_t *settings)
{
    ESP_RETURN_ON_FALSE(gnss_policy_settings_ok(settings), ESP_ERR_INVALID_ARG, TAG, "GNSS search times that cannot be used");
    nvs_handle_t nvs;
    ESP_RETURN_ON_ERROR(nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs), TAG, "GNSS setting");
    esp_err_t err = nvs_set_blob(nvs, NVS_POLICY, settings, sizeof(*settings));
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    ESP_RETURN_ON_ERROR(err, TAG, "GNSS setting");
    portENTER_CRITICAL(&s_lock);
    s_settings = *settings;
    portEXIT_CRITICAL(&s_lock);
    return ESP_OK;
}

bool timekeeping_gnss_always_on(void)
{
    return atomic_load(&s_always_on);
}

esp_err_t timekeeping_gnss_set_always_on(bool always_on)
{
    nvs_handle_t nvs;
    ESP_RETURN_ON_ERROR(nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs), TAG, "GNSS setting");
    esp_err_t err = nvs_set_u8(nvs, NVS_ALWAYS_ON, always_on ? 1 : 0);
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    ESP_RETURN_ON_ERROR(err, TAG, "GNSS setting");
    atomic_store(&s_always_on, always_on);
    /* A receiver that sleeps wakes up now. */
    if (always_on && s_gnss_task != NULL) {
        xTaskNotifyGive(s_gnss_task);
    }
    return ESP_OK;
}

void timekeeping_start(uint16_t (*battery_mv)(void), bool (*usb_power)(void))
{
    s_battery_mv = battery_mv;
    s_usb_power = usb_power;
    /* The settings from before the restart; without them the receiver saves power, with the default search times. */
    nvs_handle_t nvs;
    uint8_t always_on = 0;
    s_settings = GNSS_POLICY_DEFAULTS;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) == ESP_OK) {
        if (nvs_get_u8(nvs, NVS_ALWAYS_ON, &always_on) != ESP_OK) {
            always_on = 0;
        }
        gnss_policy_settings_t kept;
        size_t size = sizeof(kept);
        if (nvs_get_blob(nvs, NVS_POLICY, &kept, &size) == ESP_OK && size == sizeof(kept) && gnss_policy_settings_ok(&kept)) {
            s_settings = kept;
        }
        nvs_close(nvs);
    }
    atomic_store(&s_always_on, always_on != 0);
    rtc_start();
    gnss_start();
}

bool timekeeping_position(int32_t *latitude_e7, int32_t *longitude_e7, int64_t *age_seconds)
{
    portENTER_CRITICAL(&s_lock);
    const bool known = s_position.known;
    *latitude_e7 = s_position.latitude_e7;
    *longitude_e7 = s_position.longitude_e7;
    const int64_t at = s_position.at_uptime_s;
    portEXIT_CRITICAL(&s_lock);
    *age_seconds = esp_timer_get_time() / 1000000 - at;
    return known;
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

void timekeeping_gnss(timekeeping_gnss_t *gnss)
{
    portENTER_CRITICAL(&s_lock);
    gnss->state = s_gnss.state;
    gnss->state_seconds = esp_timer_get_time() / 1000000 - s_gnss.since_uptime_s;
    gnss->satellites = s_gnss.satellites;
    gnss->accuracy_m = gnss_accuracy_m(s_gnss.hdop_tenths);
    portEXIT_CRITICAL(&s_lock);
}

const char *timekeeping_gnss_state_name(timekeeping_gnss_state_t state)
{
    static const char *const NAMES[] = {"absent", "searching", "fix", "asleep", "lost", "off", "battery"};
    return NAMES[state];
}
