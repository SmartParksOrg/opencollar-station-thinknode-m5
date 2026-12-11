/*
 * Pins of the Elecrow ThinkNode M5. Private to the board component: no other component
 * names a pin.
 *
 * Every value is a row of docs/hardware/thinknode-m5.md. They are second-hand until that
 * document says "verified"; nothing here is copied from another firmware's source.
 */

#pragma once

/* SX1262, on its own SPI host. DIO2 drives the RF switch, DIO3 supplies the TCXO. */
#define BOARD_RADIO_SPI_HOST      SPI2_HOST
#define BOARD_RADIO_PIN_NSS       17
#define BOARD_RADIO_PIN_SCK       16
#define BOARD_RADIO_PIN_MOSI      15
#define BOARD_RADIO_PIN_MISO      7
#define BOARD_RADIO_PIN_RESET     6
#define BOARD_RADIO_PIN_BUSY      5
#define BOARD_RADIO_PIN_DIO1      4
#define BOARD_RADIO_PIN_POWER_EN  46

/* I/O expander PCA9557 on its own I2C bus. */
#define BOARD_EXPANDER_I2C_PORT   I2C_NUM_0
#define BOARD_EXPANDER_PIN_SDA    48
#define BOARD_EXPANDER_PIN_SCL    47
#define BOARD_EXPANDER_ADDRESS    0x18
#define BOARD_EXPANDER_IO_LED_BLUE       1
#define BOARD_EXPANDER_IO_LED_SUPPLY     2
#define BOARD_EXPANDER_IO_LED_RED        3
#define BOARD_EXPANDER_IO_PERIPH_POWER   4  /* high before radio, GNSS or display work */
#define BOARD_EXPANDER_IO_BACKLIGHT      5  /* the front light's supply; the knob dims it in hardware */
#define BOARD_EXPANDER_IO_GNSS_REVISION  7  /* input: high on PCB v2.0 (AG3352) */

/* E-paper GDEY0154D67 (controller SSD1681), 200 x 200, on its own SPI host. */
#define BOARD_EPAPER_SPI_HOST     SPI3_HOST
#define BOARD_EPAPER_PIN_CS       39
#define BOARD_EPAPER_PIN_DC       40
#define BOARD_EPAPER_PIN_RES      41
#define BOARD_EPAPER_PIN_BUSY     42
#define BOARD_EPAPER_PIN_SCLK     38
#define BOARD_EPAPER_PIN_MOSI     45

/* Not used before M5; listed so the board file is complete. */
#define BOARD_RTC_I2C_PORT        I2C_NUM_1
#define BOARD_RTC_PIN_SCL         1
#define BOARD_RTC_PIN_SDA         2
#define BOARD_RTC_ADDRESS         0x51
#define BOARD_GNSS_PIN_UART_A     19  /* RX and TX swap between PCB revisions */
#define BOARD_GNSS_PIN_UART_B     20
#define BOARD_GNSS_PIN_CORE_EN    10  /* PCB v2.0: high for the 0.8 V core rail */
#define BOARD_GNSS_PIN_RESET      13  /* v1.0: low resets; v2.0: high resets */
#define BOARD_GNSS_PIN_SWITCH_V1  10  /* the GPS switch on the side of the case, as an input */
#define BOARD_GNSS_PIN_SWITCH_V2  18
#define BOARD_GNSS_PIN_STANDBY    11  /* v1.0: high keeps the receiver awake; v2.0: an interrupt, left alone */
#define BOARD_BUTTON_PIN_1        21
#define BOARD_BUTTON_PIN_2        14
#define BOARD_BUZZER_PIN          9
#define BOARD_BUZZER_HZ           2700  /* a tone that small buzzers give well */
#define BOARD_BATTERY_PIN_ADC     8   /* ADC1 channel 7, divider factor 2 */
#define BOARD_BATTERY_ADC_CHANNEL 7
#define BOARD_BATTERY_DIVIDER     2
#define BOARD_USB_DETECT_PIN      12
