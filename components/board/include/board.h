/*
 * Board support for the Elecrow ThinkNode M5: pins, I/O expander, power rails and
 * PCB revision detection. Pin numbers live in this component and nowhere else.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Where the SX1262 sits. The radio component is the only user. */
typedef struct {
    spi_host_device_t host;
    gpio_num_t sclk;
    gpio_num_t mosi;
    gpio_num_t miso;
    gpio_num_t nss;
    gpio_num_t reset;
    gpio_num_t busy;
    gpio_num_t dio1;
} board_radio_bus_t;

/** Where the e-paper sits, on an SPI host of its own. The display component is the only user. */
typedef struct {
    spi_host_device_t host;
    gpio_num_t sclk;
    gpio_num_t mosi;
    gpio_num_t cs;
    gpio_num_t dc;
    gpio_num_t reset;
    gpio_num_t busy;
} board_display_bus_t;

/** The two buttons, the battery measurement and the USB power sense. The ui component is the only user. */
typedef struct {
    gpio_num_t button_a;       /**< pressed is low; needs a pull-up */
    gpio_num_t button_b;
    gpio_num_t usb_detect;     /**< high when USB power is present */
    int battery_adc_channel;   /**< on ADC unit 1 */
    int battery_divider;       /**< the pin sees the battery voltage divided by this */
} board_ui_pins_t;

/** The clock chip, on an I2C bus of its own. The timekeeping component is the only user. */
typedef struct {
    int i2c_port;
    gpio_num_t scl;
    gpio_num_t sda;
    uint8_t address;
} board_rtc_bus_t;

/** The GNSS receiver's serial lines, as seen from the processor, for this PCB revision. */
typedef struct {
    gpio_num_t rx; /**< bits from the receiver */
    gpio_num_t tx; /**< bits to the receiver */
} board_gnss_uart_t;

/** The PCB revision, told by the GNSS revision input of the I/O expander. */
typedef enum {
    BOARD_PCB_V1_0, /**< GNSS L76K */
    BOARD_PCB_V2_0, /**< GNSS AG3352 */
} board_pcb_revision_t;

/**
 * Bring the board to the state the radio needs: find the I/O expander, switch the
 * peripheral power on, read the PCB revision and power the radio. Call once, first.
 *
 * Returns an error when the expander does not answer; nothing else can work then.
 */
esp_err_t board_init(void);

/** The radio's SPI host and pins. */
const board_radio_bus_t *board_radio_bus(void);

/** The e-paper's SPI host and pins. */
const board_display_bus_t *board_display_bus(void);

/** The buttons, the battery measurement and the USB power sense. */
const board_ui_pins_t *board_ui_pins(void);

/** The clock chip's bus and address. */
const board_rtc_bus_t *board_rtc_bus(void);

/**
 * Power the GNSS receiver and take it out of reset, in the way of this PCB revision, and
 * give its serial lines. Call after board_init().
 */
esp_err_t board_gnss_power_on(board_gnss_uart_t *uart);

/**
 * The GPS switch on the side of the case: true when it is set to on. The switch is a signal
 * only; the firmware lets the receiver sleep when it is off. Call after board_gnss_power_on().
 */
bool board_gnss_switch_on(void);

/**
 * Let the GNSS receiver sleep, or wake it. A sleeping receiver keeps what it knows where
 * the PCB revision allows it. Call after board_gnss_power_on().
 */
esp_err_t board_gnss_sleep(bool sleep);

/**
 * Switch the supply of the screen's front light on or off. The knob on top of the case sets
 * its brightness in hardware; the firmware cannot read the knob. board_init() leaves the light
 * off; the interface switches it on at its start (D117). Call from one task only, after board_init().
 */
esp_err_t board_front_light(bool on);

/**
 * Sound the buzzer, or silence it. It is silent after board_init(). Call from one task only.
 */
esp_err_t board_buzzer(bool on);

/**
 * Switch the blue LED on or off; it is off after board_init(). Call from the task that
 * calls board_front_light().
 */
esp_err_t board_blue_led(bool on);

/**
 * Light the red LED, or give it back to the board. With USB power the board uses it as its
 * own charging light; on the battery it is dark unless the firmware lights it. Call from
 * the task that calls board_front_light().
 */
esp_err_t board_red_led(bool on);

/** The PCB revision read by board_init(). */
board_pcb_revision_t board_pcb_revision(void);

#ifdef __cplusplus
}
#endif
