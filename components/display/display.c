/*
 * E-paper display: GDEY0154D67, 1.54 inch, 200 x 200, controller SSD1681.
 *
 * Written from the SSD1681 datasheet. Not yet run on a device: the orientation of the
 * image and the refresh are to be checked on the first unit (docs/hardware/thinknode-m5.md).
 */

#include "display.h"

#include <stdint.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "board.h"

static const char *TAG = "display";

#define DISPLAY_WIDTH        200
#define DISPLAY_HEIGHT       200
#define DISPLAY_ROW_BYTES    (DISPLAY_WIDTH / 8)
#define DISPLAY_FRAME_BYTES  (DISPLAY_ROW_BYTES * DISPLAY_HEIGHT)

/* SSD1681 commands. */
#define SSD1681_DRIVER_OUTPUT_CONTROL  0x01
#define SSD1681_DEEP_SLEEP_MODE        0x10
#define SSD1681_DATA_ENTRY_MODE        0x11
#define SSD1681_SW_RESET               0x12
#define SSD1681_TEMPERATURE_SENSOR     0x18
#define SSD1681_MASTER_ACTIVATION      0x20
#define SSD1681_DISPLAY_UPDATE_2       0x22
#define SSD1681_WRITE_RAM_BW           0x24
#define SSD1681_WRITE_RAM_RED          0x26
#define SSD1681_BORDER_WAVEFORM        0x3C
#define SSD1681_RAM_X_RANGE            0x44
#define SSD1681_RAM_Y_RANGE            0x45
#define SSD1681_RAM_X_COUNTER          0x4E
#define SSD1681_RAM_Y_COUNTER          0x4F

#define DISPLAY_SPI_HZ           (4 * 1000 * 1000)
#define DISPLAY_RESET_MS         10
#define DISPLAY_BUSY_TIMEOUT_MS  10000 /* a full refresh takes a few seconds */

/* The logo: a binary PBM, "P4\n200 200\n" and then one bit per pixel, 1 is black. */
extern const uint8_t logo_pbm_start[] asm("_binary_logo_200x200_pbm_start");
extern const uint8_t logo_pbm_end[] asm("_binary_logo_200x200_pbm_end");
static const char LOGO_PBM_HEADER[] = "P4\n200 200\n";

static const board_display_bus_t *s_bus;
static spi_device_handle_t s_spi;

/* BUSY is high while the controller works. */
static esp_err_t wait_while_busy(void)
{
    const TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(DISPLAY_BUSY_TIMEOUT_MS);
    while (gpio_get_level(s_bus->busy) != 0) {
        ESP_RETURN_ON_FALSE(xTaskGetTickCount() < deadline, ESP_ERR_TIMEOUT, TAG,
                            "BUSY stays high: no display, no power, or a wrong pin");
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return ESP_OK;
}

/* D/C low for a command, high for its data. */
static esp_err_t send(int is_data, const uint8_t *bytes, size_t length)
{
    ESP_RETURN_ON_ERROR(gpio_set_level(s_bus->dc, is_data), TAG, "D/C");
    spi_transaction_t transaction = {
        .length = 8 * length,
        .tx_buffer = bytes,
    };
    return spi_device_polling_transmit(s_spi, &transaction);
}

static esp_err_t command(uint8_t opcode, const uint8_t *data, size_t length)
{
    ESP_RETURN_ON_ERROR(send(0, &opcode, 1), TAG, "command 0x%02x", opcode);
    if (length > 0) {
        ESP_RETURN_ON_ERROR(send(1, data, length), TAG, "data of command 0x%02x", opcode);
    }
    return ESP_OK;
}

/* One frame into a RAM of the controller. In the RAM 1 is white, in the PBM 1 is black. */
static esp_err_t write_frame(uint8_t ram, const uint8_t *pbm_bits)
{
    ESP_RETURN_ON_ERROR(command(SSD1681_RAM_X_COUNTER, (const uint8_t[]){0x00}, 1), TAG, "RAM X");
    ESP_RETURN_ON_ERROR(command(SSD1681_RAM_Y_COUNTER, (const uint8_t[]){0x00, 0x00}, 2), TAG, "RAM Y");
    ESP_RETURN_ON_ERROR(command(ram, NULL, 0), TAG, "write RAM");
    uint8_t row[DISPLAY_ROW_BYTES];
    for (int y = 0; y < DISPLAY_HEIGHT; y++) {
        for (int i = 0; i < DISPLAY_ROW_BYTES; i++) {
            row[i] = (uint8_t)~pbm_bits[y * DISPLAY_ROW_BYTES + i];
        }
        ESP_RETURN_ON_ERROR(send(1, row, sizeof(row)), TAG, "row %d", y);
    }
    return ESP_OK;
}

static esp_err_t panel_start(void)
{
    ESP_RETURN_ON_ERROR(gpio_set_level(s_bus->reset, 0), TAG, "reset low");
    vTaskDelay(pdMS_TO_TICKS(DISPLAY_RESET_MS));
    ESP_RETURN_ON_ERROR(gpio_set_level(s_bus->reset, 1), TAG, "reset high");
    vTaskDelay(pdMS_TO_TICKS(DISPLAY_RESET_MS));
    ESP_RETURN_ON_ERROR(wait_while_busy(), TAG, "after reset");
    ESP_RETURN_ON_ERROR(command(SSD1681_SW_RESET, NULL, 0), TAG, "software reset");
    ESP_RETURN_ON_ERROR(wait_while_busy(), TAG, "after software reset");

    /* 200 gate lines, default scan order. */
    ESP_RETURN_ON_ERROR(command(SSD1681_DRIVER_OUTPUT_CONTROL,
                                (const uint8_t[]){(DISPLAY_HEIGHT - 1) & 0xFF, (DISPLAY_HEIGHT - 1) >> 8, 0x00}, 3),
                        TAG, "driver output");
    /* The address counter runs left to right, then top to bottom. */
    ESP_RETURN_ON_ERROR(command(SSD1681_DATA_ENTRY_MODE, (const uint8_t[]){0x03}, 1), TAG, "data entry");
    ESP_RETURN_ON_ERROR(command(SSD1681_RAM_X_RANGE, (const uint8_t[]){0x00, DISPLAY_ROW_BYTES - 1}, 2), TAG,
                        "RAM X range");
    ESP_RETURN_ON_ERROR(command(SSD1681_RAM_Y_RANGE,
                                (const uint8_t[]){0x00, 0x00, (DISPLAY_HEIGHT - 1) & 0xFF, (DISPLAY_HEIGHT - 1) >> 8},
                                4),
                        TAG, "RAM Y range");
    ESP_RETURN_ON_ERROR(command(SSD1681_BORDER_WAVEFORM, (const uint8_t[]){0x05}, 1), TAG, "border");
    /* The controller's own temperature sensor picks the waveform. */
    ESP_RETURN_ON_ERROR(command(SSD1681_TEMPERATURE_SENSOR, (const uint8_t[]){0x80}, 1), TAG, "temperature sensor");
    return ESP_OK;
}

esp_err_t display_init(void)
{
    s_bus = board_display_bus();

    const gpio_config_t output_config = {
        .pin_bit_mask = (1ULL << s_bus->dc) | (1ULL << s_bus->reset),
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_set_level(s_bus->reset, 1), TAG, "reset level");
    ESP_RETURN_ON_ERROR(gpio_config(&output_config), TAG, "D/C and reset pins");
    const gpio_config_t input_config = {
        .pin_bit_mask = 1ULL << s_bus->busy,
        .mode = GPIO_MODE_INPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&input_config), TAG, "BUSY pin");

    const spi_bus_config_t bus_config = {
        .sclk_io_num = s_bus->sclk,
        .mosi_io_num = s_bus->mosi,
        .miso_io_num = -1,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(s_bus->host, &bus_config, SPI_DMA_DISABLED), TAG, "SPI bus");
    const spi_device_interface_config_t device_config = {
        .clock_speed_hz = DISPLAY_SPI_HZ,
        .mode = 0,
        .spics_io_num = s_bus->cs,
        .queue_size = 1,
    };
    ESP_RETURN_ON_ERROR(spi_bus_add_device(s_bus->host, &device_config, &s_spi), TAG, "SPI device");
    return ESP_OK;
}

esp_err_t display_show(const uint8_t *picture)
{
    ESP_RETURN_ON_FALSE(s_spi != NULL && picture != NULL, ESP_ERR_INVALID_STATE, TAG, "display_init() comes first");
    ESP_RETURN_ON_ERROR(panel_start(), TAG, "panel start");
    /* Both RAMs get the image, so a later partial refresh starts from what is shown. */
    ESP_RETURN_ON_ERROR(write_frame(SSD1681_WRITE_RAM_BW, picture), TAG, "image");
    ESP_RETURN_ON_ERROR(write_frame(SSD1681_WRITE_RAM_RED, picture), TAG, "previous image");
    /* Full refresh: clock and analog on, load temperature and waveform, display, all off. */
    ESP_RETURN_ON_ERROR(command(SSD1681_DISPLAY_UPDATE_2, (const uint8_t[]){0xF7}, 1), TAG, "update mode");
    ESP_RETURN_ON_ERROR(command(SSD1681_MASTER_ACTIVATION, NULL, 0), TAG, "refresh");
    ESP_RETURN_ON_ERROR(wait_while_busy(), TAG, "refresh");
    /* The image stays without power. A hardware reset wakes the panel again. */
    ESP_RETURN_ON_ERROR(command(SSD1681_DEEP_SLEEP_MODE, (const uint8_t[]){0x01}, 1), TAG, "deep sleep");
    return ESP_OK;
}

esp_err_t display_show_logo(void)
{
    const size_t header = strlen(LOGO_PBM_HEADER);
    ESP_RETURN_ON_FALSE((size_t)(logo_pbm_end - logo_pbm_start) == header + DISPLAY_FRAME_BYTES &&
                            memcmp(logo_pbm_start, LOGO_PBM_HEADER, header) == 0,
                        ESP_ERR_INVALID_SIZE, TAG, "the embedded logo is not a 200 x 200 binary PBM");
    ESP_RETURN_ON_ERROR(display_show(logo_pbm_start + header), TAG, "logo");
    ESP_LOGI(TAG, "the Smart Parks logo is on the display");
    return ESP_OK;
}
