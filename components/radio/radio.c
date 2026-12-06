/*
 * SX1262 radio: the HAL, the radio profiles and the RX task. The radio task is the
 * sole owner of the radio's SPI host.
 *
 * M1: the SPI link only. The chip is reset and asked for its status and its version
 * string. Profiles and the RX task come with M2.
 */

#include "radio.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "board.h"

static const char *TAG = "radio";

/*
 * The radio must not transmit in M1 to M3 (docs/decisions.md, D2 and D13). There is no
 * transmit code in this tree, so a build that asks for it is a mistake.
 */
#if CONFIG_STATION_RADIO_TX_ENABLE
#error "CONFIG_STATION_RADIO_TX_ENABLE is on, but the station must not transmit before M4."
#endif

/* SX126x commands used in M1. Both only read. */
#define SX126X_CMD_GET_STATUS        0xC0
#define SX126X_CMD_READ_REGISTER     0x1D
#define SX126X_REG_VERSION_STRING    0x0320
#define SX126X_VERSION_STRING_BYTES  16

/* Status byte: bits 6 to 4 are the chip mode. */
#define SX126X_STATUS_CHIP_MODE(status)  (((status) >> 4) & 0x07)
#define SX126X_CHIP_MODE_STBY_RC         0x02

#define RADIO_SPI_HZ           (2 * 1000 * 1000)
#define RADIO_RESET_LOW_MS     10
#define RADIO_BUSY_TIMEOUT_MS  1000

static const board_radio_bus_t *s_bus;
static spi_device_handle_t s_spi;

/* The chip takes a command only while BUSY is low. */
static esp_err_t wait_while_busy(void)
{
    const TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(RADIO_BUSY_TIMEOUT_MS);
    while (gpio_get_level(s_bus->busy) != 0) {
        ESP_RETURN_ON_FALSE(xTaskGetTickCount() < deadline, ESP_ERR_TIMEOUT, TAG,
                            "BUSY stays high: no radio, no power, or a wrong pin");
        vTaskDelay(1);
    }
    return ESP_OK;
}

/* One command: `length` bytes out and the same number in, NSS low for all of them. */
static esp_err_t transfer(const uint8_t *tx, uint8_t *rx, size_t length)
{
    ESP_RETURN_ON_ERROR(wait_while_busy(), TAG, "before a command");
    spi_transaction_t transaction = {
        .length = 8 * length,
        .tx_buffer = tx,
        .rx_buffer = rx,
    };
    return spi_device_polling_transmit(s_spi, &transaction);
}

static esp_err_t bus_init(void)
{
    const gpio_config_t reset_config = {
        .pin_bit_mask = 1ULL << s_bus->reset,
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_set_level(s_bus->reset, 1), TAG, "reset level");
    ESP_RETURN_ON_ERROR(gpio_config(&reset_config), TAG, "reset pin");

    const gpio_config_t input_config = {
        .pin_bit_mask = (1ULL << s_bus->busy) | (1ULL << s_bus->dio1),
        .mode = GPIO_MODE_INPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&input_config), TAG, "BUSY and DIO1 pins");

    const spi_bus_config_t bus_config = {
        .sclk_io_num = s_bus->sclk,
        .mosi_io_num = s_bus->mosi,
        .miso_io_num = s_bus->miso,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(s_bus->host, &bus_config, SPI_DMA_DISABLED), TAG, "SPI bus");

    const spi_device_interface_config_t device_config = {
        .clock_speed_hz = RADIO_SPI_HZ,
        .mode = 0,
        .spics_io_num = s_bus->nss,
        .queue_size = 1,
    };
    ESP_RETURN_ON_ERROR(spi_bus_add_device(s_bus->host, &device_config, &s_spi), TAG, "SPI device");
    return ESP_OK;
}

static esp_err_t reset(void)
{
    ESP_RETURN_ON_ERROR(gpio_set_level(s_bus->reset, 0), TAG, "reset low");
    vTaskDelay(pdMS_TO_TICKS(RADIO_RESET_LOW_MS));
    ESP_RETURN_ON_ERROR(gpio_set_level(s_bus->reset, 1), TAG, "reset high");
    vTaskDelay(pdMS_TO_TICKS(RADIO_RESET_LOW_MS));
    return wait_while_busy();
}

static esp_err_t get_status(uint8_t *status)
{
    const uint8_t tx[2] = {SX126X_CMD_GET_STATUS, 0x00};
    uint8_t rx[2] = {0};
    ESP_RETURN_ON_ERROR(transfer(tx, rx, sizeof(tx)), TAG, "GetStatus");
    *status = rx[1];
    return ESP_OK;
}

/* The version string as text, with anything unprintable shown as a dot. */
static esp_err_t read_version_string(char text[SX126X_VERSION_STRING_BYTES + 1])
{
    /* opcode, address high, address low, one status byte, then the data */
    uint8_t tx[4 + SX126X_VERSION_STRING_BYTES] = {
        SX126X_CMD_READ_REGISTER,
        SX126X_REG_VERSION_STRING >> 8,
        SX126X_REG_VERSION_STRING & 0xFF,
    };
    uint8_t rx[sizeof(tx)] = {0};
    ESP_RETURN_ON_ERROR(transfer(tx, rx, sizeof(tx)), TAG, "ReadRegister");
    for (size_t i = 0; i < SX126X_VERSION_STRING_BYTES; i++) {
        const uint8_t byte = rx[4 + i];
        text[i] = (byte >= 0x20 && byte < 0x7F) ? (char)byte : (byte == 0 ? ' ' : '.');
    }
    text[SX126X_VERSION_STRING_BYTES] = '\0';
    return ESP_OK;
}

esp_err_t radio_init(void)
{
    s_bus = board_radio_bus();
    ESP_RETURN_ON_ERROR(bus_init(), TAG, "radio bus");
    ESP_RETURN_ON_ERROR(reset(), TAG, "radio reset");

    uint8_t status = 0;
    ESP_RETURN_ON_ERROR(get_status(&status), TAG, "radio status");
    char version[SX126X_VERSION_STRING_BYTES + 1];
    ESP_RETURN_ON_ERROR(read_version_string(version), TAG, "radio version");
    ESP_LOGI(TAG, "status 0x%02x (chip mode %d), version string \"%s\"", status,
             SX126X_STATUS_CHIP_MODE(status), version);

    /* After a reset the chip is in standby on its RC oscillator. Lines stuck low or high
       give 0x00 or 0xFF, which is neither. */
    ESP_RETURN_ON_FALSE(SX126X_STATUS_CHIP_MODE(status) == SX126X_CHIP_MODE_STBY_RC, ESP_ERR_NOT_FOUND,
                        TAG, "no SX126x in standby answers on SPI");
    if (strncmp(version, "SX126", 5) != 0) {
        ESP_LOGW(TAG, "the version string does not start with SX126; note it in the hardware document");
    }
    ESP_LOGI(TAG, "SX126x answers on SPI, in standby; the radio is not configured and does not receive yet");
    return ESP_OK;
}
