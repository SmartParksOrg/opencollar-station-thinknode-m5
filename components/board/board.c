/*
 * Board support for the Elecrow ThinkNode M5: pins, I/O expander, power rails and
 * PCB revision detection.
 *
 * The buzzer gets a tone from the LEDC timer when the station wants to be heard.
 */

#include "board.h"

#include <stdbool.h>
#include <stdint.h>

#include "driver/i2c_master.h"
#include "driver/ledc.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "board_pins.h"

static const char *TAG = "board";

/* PCA9557 registers. */
#define PCA9557_REG_INPUT     0x00
#define PCA9557_REG_OUTPUT    0x01
#define PCA9557_REG_POLARITY  0x02 /* resets to 0xF0: IO4 to IO7 read inverted */
#define PCA9557_REG_CONFIG    0x03 /* 1 = input; resets to 0xFF */

#define I2C_TIMEOUT_MS        100
#define RAIL_SETTLE_MS        50

static const board_radio_bus_t s_radio_bus = {
    .host = BOARD_RADIO_SPI_HOST,
    .sclk = BOARD_RADIO_PIN_SCK,
    .mosi = BOARD_RADIO_PIN_MOSI,
    .miso = BOARD_RADIO_PIN_MISO,
    .nss = BOARD_RADIO_PIN_NSS,
    .reset = BOARD_RADIO_PIN_RESET,
    .busy = BOARD_RADIO_PIN_BUSY,
    .dio1 = BOARD_RADIO_PIN_DIO1,
};

static const board_display_bus_t s_display_bus = {
    .host = BOARD_EPAPER_SPI_HOST,
    .sclk = BOARD_EPAPER_PIN_SCLK,
    .mosi = BOARD_EPAPER_PIN_MOSI,
    .cs = BOARD_EPAPER_PIN_CS,
    .dc = BOARD_EPAPER_PIN_DC,
    .reset = BOARD_EPAPER_PIN_RES,
    .busy = BOARD_EPAPER_PIN_BUSY,
};

static const board_ui_pins_t s_ui_pins = {
    .button_a = BOARD_BUTTON_PIN_1,
    .button_b = BOARD_BUTTON_PIN_2,
    .usb_detect = BOARD_USB_DETECT_PIN,
    .battery_adc_channel = BOARD_BATTERY_ADC_CHANNEL,
    .battery_divider = BOARD_BATTERY_DIVIDER,
};

static const board_rtc_bus_t s_rtc_bus = {
    .i2c_port = BOARD_RTC_I2C_PORT,
    .scl = BOARD_RTC_PIN_SCL,
    .sda = BOARD_RTC_PIN_SDA,
    .address = BOARD_RTC_ADDRESS,
};

static i2c_master_dev_handle_t s_expander;
static uint8_t s_expander_levels; /* what the expander's output register holds */
static uint8_t s_expander_inputs; /* what its configuration register holds: 1 = input */
static board_pcb_revision_t s_revision;

static esp_err_t expander_write(uint8_t reg, uint8_t value)
{
    const uint8_t frame[] = {reg, value};
    return i2c_master_transmit(s_expander, frame, sizeof(frame), I2C_TIMEOUT_MS);
}

static esp_err_t expander_read(uint8_t reg, uint8_t *value)
{
    return i2c_master_transmit_receive(s_expander, &reg, 1, value, 1, I2C_TIMEOUT_MS);
}

static esp_err_t expander_init(void)
{
    const i2c_master_bus_config_t bus_config = {
        .i2c_port = BOARD_EXPANDER_I2C_PORT,
        .sda_io_num = BOARD_EXPANDER_PIN_SDA,
        .scl_io_num = BOARD_EXPANDER_PIN_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    i2c_master_bus_handle_t bus;
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus_config, &bus), TAG, "I2C bus");
    ESP_RETURN_ON_ERROR(i2c_master_probe(bus, BOARD_EXPANDER_ADDRESS, I2C_TIMEOUT_MS), TAG,
                        "no I/O expander at 0x%02x", BOARD_EXPANDER_ADDRESS);

    const i2c_device_config_t device_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = BOARD_EXPANDER_ADDRESS,
        .scl_speed_hz = 100000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus, &device_config, &s_expander), TAG,
                        "I/O expander device");

    /* Read pins as they are: the chip inverts IO4 to IO7 after reset. */
    ESP_RETURN_ON_ERROR(expander_write(PCA9557_REG_POLARITY, 0x00), TAG, "expander polarity");
    return ESP_OK;
}

static esp_err_t peripheral_power_on(void)
{
    /* The levels first, then the direction, so the power pin never drives low. The front
       light and the blue LED start off. Every other pin stays an input, as after reset: the
       red LED is the board's own power and charging light. */
    const uint8_t power = 1u << BOARD_EXPANDER_IO_PERIPH_POWER;
    const uint8_t outputs = power | 1u << BOARD_EXPANDER_IO_BACKLIGHT | 1u << BOARD_EXPANDER_IO_LED_BLUE |
                            1u << BOARD_EXPANDER_IO_LED_SUPPLY;
    ESP_RETURN_ON_ERROR(expander_write(PCA9557_REG_OUTPUT, power), TAG, "expander output");
    ESP_RETURN_ON_ERROR(expander_write(PCA9557_REG_CONFIG, (uint8_t)~outputs), TAG, "expander config");
    s_expander_levels = power;
    s_expander_inputs = (uint8_t)~outputs;
    return ESP_OK;
}

static esp_err_t radio_power_on(void)
{
    const gpio_config_t config = {
        .pin_bit_mask = 1ULL << BOARD_RADIO_PIN_POWER_EN,
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&config), TAG, "radio power pin");
    ESP_RETURN_ON_ERROR(gpio_set_level(BOARD_RADIO_PIN_POWER_EN, 1), TAG, "radio power on");
    return ESP_OK;
}

esp_err_t board_init(void)
{
    ESP_RETURN_ON_ERROR(expander_init(), TAG, "I/O expander");
    ESP_LOGI(TAG, "I/O expander PCA9557 answers at 0x%02x", BOARD_EXPANDER_ADDRESS);

    ESP_RETURN_ON_ERROR(peripheral_power_on(), TAG, "peripheral power");
    ESP_RETURN_ON_ERROR(radio_power_on(), TAG, "radio power");
    vTaskDelay(pdMS_TO_TICKS(RAIL_SETTLE_MS));

    uint8_t inputs = 0;
    ESP_RETURN_ON_ERROR(expander_read(PCA9557_REG_INPUT, &inputs), TAG, "expander inputs");
    const bool power_reads_high = inputs & (1u << BOARD_EXPANDER_IO_PERIPH_POWER);
    s_revision = (inputs & (1u << BOARD_EXPANDER_IO_GNSS_REVISION)) ? BOARD_PCB_V2_0 : BOARD_PCB_V1_0;
    ESP_LOGI(TAG, "expander inputs 0x%02x, peripheral power reads %s", inputs,
             power_reads_high ? "high" : "LOW");
    ESP_LOGI(TAG, "PCB revision %s", s_revision == BOARD_PCB_V2_0 ? "v2.0 (GNSS AG3352)" : "v1.0 (GNSS L76K)");
    ESP_RETURN_ON_FALSE(power_reads_high, ESP_ERR_INVALID_STATE, TAG,
                        "peripheral power was set high but reads low");
    return ESP_OK;
}

const board_radio_bus_t *board_radio_bus(void)
{
    return &s_radio_bus;
}

const board_display_bus_t *board_display_bus(void)
{
    return &s_display_bus;
}

const board_ui_pins_t *board_ui_pins(void)
{
    return &s_ui_pins;
}

const board_rtc_bus_t *board_rtc_bus(void)
{
    return &s_rtc_bus;
}

esp_err_t board_gnss_power_on(board_gnss_uart_t *uart)
{
    /* The two revisions cross the serial lines the other way, and reset with opposite levels. */
    const bool v2 = s_revision == BOARD_PCB_V2_0;
    uart->rx = v2 ? BOARD_GNSS_PIN_UART_B : BOARD_GNSS_PIN_UART_A;
    uart->tx = v2 ? BOARD_GNSS_PIN_UART_A : BOARD_GNSS_PIN_UART_B;

    gpio_config_t outputs = {
        .pin_bit_mask = 1ULL << BOARD_GNSS_PIN_RESET,
        .mode = GPIO_MODE_OUTPUT,
    };
    if (v2) {
        /* AG3352: its 0.8 V core rail is switched on here; a high level on reset resets. */
        outputs.pin_bit_mask |= 1ULL << BOARD_GNSS_PIN_CORE_EN;
        ESP_RETURN_ON_ERROR(gpio_config(&outputs), TAG, "GNSS pins");
        ESP_RETURN_ON_ERROR(gpio_set_level(BOARD_GNSS_PIN_CORE_EN, 1), TAG, "GNSS core rail");
        ESP_RETURN_ON_ERROR(gpio_set_level(BOARD_GNSS_PIN_RESET, 0), TAG, "GNSS out of reset");
    } else {
        /* L76K: a low level on reset resets, and a high level on standby keeps it awake.
           GPIO10 senses the GPS switch on this revision and must stay an input. */
        outputs.pin_bit_mask |= 1ULL << BOARD_GNSS_PIN_STANDBY;
        ESP_RETURN_ON_ERROR(gpio_config(&outputs), TAG, "GNSS pins");
        ESP_RETURN_ON_ERROR(gpio_set_level(BOARD_GNSS_PIN_STANDBY, 1), TAG, "GNSS awake");
        ESP_RETURN_ON_ERROR(gpio_set_level(BOARD_GNSS_PIN_RESET, 1), TAG, "GNSS out of reset");
    }
    /* The GPS switch does not take the receiver's power away: it is a signal to read. */
    const gpio_config_t slide_switch = {
        .pin_bit_mask = 1ULL << (v2 ? BOARD_GNSS_PIN_SWITCH_V2 : BOARD_GNSS_PIN_SWITCH_V1),
        .mode = GPIO_MODE_INPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&slide_switch), TAG, "GPS switch");
    return ESP_OK;
}

bool board_gnss_switch_on(void)
{
    return gpio_get_level(s_revision == BOARD_PCB_V2_0 ? BOARD_GNSS_PIN_SWITCH_V2 : BOARD_GNSS_PIN_SWITCH_V1) != 0;
}

esp_err_t board_gnss_sleep(bool sleep)
{
    if (s_revision == BOARD_PCB_V2_0) {
        /* AG3352: its core rail off and on again. */
        return gpio_set_level(BOARD_GNSS_PIN_CORE_EN, sleep ? 0 : 1);
    }
    /* L76K: a low level on standby lets it sleep and keeps its memory. */
    return gpio_set_level(BOARD_GNSS_PIN_STANDBY, sleep ? 0 : 1);
}

static esp_err_t expander_set(uint8_t levels)
{
    ESP_RETURN_ON_ERROR(expander_write(PCA9557_REG_OUTPUT, levels), TAG, "expander output");
    s_expander_levels = levels;
    return ESP_OK;
}

esp_err_t board_front_light(bool on)
{
    const uint8_t light = 1u << BOARD_EXPANDER_IO_BACKLIGHT;
    return expander_set(on ? s_expander_levels | light : s_expander_levels & (uint8_t)~light);
}

/* Set one LED's level; the LEDs' supply is on while one of them is. */
static esp_err_t led_set(uint8_t led, bool on)
{
    const uint8_t leds = 1u << BOARD_EXPANDER_IO_LED_BLUE | 1u << BOARD_EXPANDER_IO_LED_RED;
    const uint8_t supply = 1u << BOARD_EXPANDER_IO_LED_SUPPLY;
    uint8_t levels = on ? s_expander_levels | led : s_expander_levels & (uint8_t)~led;
    levels = (levels & leds) ? levels | supply : levels & (uint8_t)~supply;
    return expander_set(levels);
}

esp_err_t board_blue_led(bool on)
{
    return led_set(1u << BOARD_EXPANDER_IO_LED_BLUE, on);
}

esp_err_t board_red_led(bool on)
{
    /* The pin drives only while the LED is lit; otherwise it is an input again and the
       LED is the board's own. */
    const uint8_t red = 1u << BOARD_EXPANDER_IO_LED_RED;
    ESP_RETURN_ON_ERROR(led_set(red, on), TAG, "red LED");
    const uint8_t inputs = on ? s_expander_inputs & (uint8_t)~red : s_expander_inputs | red;
    ESP_RETURN_ON_ERROR(expander_write(PCA9557_REG_CONFIG, inputs), TAG, "expander config");
    s_expander_inputs = inputs;
    return ESP_OK;
}

esp_err_t board_buzzer(bool on)
{
    /* A buzzer without an oscillator of its own: it sounds while the pin carries a square wave. */
    static bool ready;
    if (!ready) {
        const ledc_timer_config_t timer = {
            .speed_mode = LEDC_LOW_SPEED_MODE,
            .duty_resolution = LEDC_TIMER_10_BIT,
            .timer_num = LEDC_TIMER_0,
            .freq_hz = BOARD_BUZZER_HZ,
            .clk_cfg = LEDC_AUTO_CLK,
        };
        ESP_RETURN_ON_ERROR(ledc_timer_config(&timer), TAG, "buzzer timer");
        const ledc_channel_config_t channel = {
            .gpio_num = BOARD_BUZZER_PIN,
            .speed_mode = LEDC_LOW_SPEED_MODE,
            .channel = LEDC_CHANNEL_0,
            .timer_sel = LEDC_TIMER_0,
            .duty = 0,
        };
        ESP_RETURN_ON_ERROR(ledc_channel_config(&channel), TAG, "buzzer channel");
        ready = true;
    }
    /* Half of the time high is the loudest; no wave at all is silence, with the pin low. */
    ESP_RETURN_ON_ERROR(ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, on ? 512 : 0), TAG, "buzzer duty");
    return ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

board_pcb_revision_t board_pcb_revision(void)
{
    return s_revision;
}
