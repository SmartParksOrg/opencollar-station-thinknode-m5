/*
 * SX1262 radio: receive only.
 *
 * Written from the SX1261/2 datasheet (DS.SX1261-2.W.APP). The command set below is what
 * continuous LoRa reception needs and nothing more: there is no SetTx, no PA
 * configuration and no write to the data buffer, so this file cannot make the chip
 * transmit. Not yet run on a device.
 */

#include "radio.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/queue.h"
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

/* Commands. Every one configures, reads or receives. */
#define CMD_CLEAR_IRQ_STATUS        0x02
#define CMD_CLEAR_DEVICE_ERRORS     0x07
#define CMD_SET_DIO_IRQ_PARAMS      0x08
#define CMD_WRITE_REGISTER          0x0D
#define CMD_GET_IRQ_STATUS          0x12
#define CMD_GET_RX_BUFFER_STATUS    0x13
#define CMD_GET_PACKET_STATUS       0x14
#define CMD_READ_REGISTER           0x1D
#define CMD_READ_BUFFER             0x1E
#define CMD_SET_STANDBY             0x80
#define CMD_SET_RX                  0x82
#define CMD_SET_RF_FREQUENCY        0x86
#define CMD_CALIBRATE               0x89
#define CMD_SET_PACKET_TYPE         0x8A
#define CMD_SET_MODULATION_PARAMS   0x8B
#define CMD_SET_PACKET_PARAMS       0x8C
#define CMD_SET_BUFFER_BASE_ADDRESS 0x8F
#define CMD_SET_DIO3_AS_TCXO_CTRL   0x97
#define CMD_CALIBRATE_IMAGE         0x98
#define CMD_SET_DIO2_AS_RF_SWITCH   0x9D
#define CMD_GET_STATUS              0xC0

/* Registers. */
#define REG_VERSION_STRING          0x0320
#define REG_IQ_POLARITY             0x0736
#define REG_LORA_SYNC_WORD          0x0740
#define REG_RX_GAIN                 0x08AC

#define VERSION_STRING_BYTES        16
#define STATUS_CHIP_MODE(status)    (((status) >> 4) & 0x07)
#define CHIP_MODE_STBY_RC           0x02

#define IRQ_RX_DONE                 0x0002
#define IRQ_HEADER_ERROR            0x0020
#define IRQ_CRC_ERROR               0x0040
#define IRQ_RX_MASK                 (IRQ_RX_DONE | IRQ_HEADER_ERROR | IRQ_CRC_ERROR)

#define STANDBY_RC                  0x00
#define PACKET_TYPE_LORA            0x01
#define TCXO_3V3                    0x07
#define TCXO_STARTUP_STEPS          320    /* 5 ms in steps of 15.625 us */
#define CALIBRATE_ALL               0x7F
#define IMAGE_863_870_MHZ_LOW       0xD7
#define IMAGE_863_870_MHZ_HIGH      0xDB
#define LORA_CR_4_5                 0x01
#define LORA_HEADER_EXPLICIT        0x00
#define LORA_CRC_ON                 0x01
#define LORA_IQ_STANDARD            0x00
#define LORA_PREAMBLE_SYMBOLS       8
#define LORA_SYNC_WORD_PUBLIC_HIGH  0x34   /* LoRaWAN public: 0x34 on the air, 0x3444 here */
#define LORA_SYNC_WORD_PUBLIC_LOW   0x44
#define RX_GAIN_BOOSTED             0x96
#define RX_CONTINUOUS               0xFFFFFF
#define XTAL_HZ                     32000000ULL

#define SPI_HZ                      (2 * 1000 * 1000)
#define RESET_MS                    10
#define BUSY_TIMEOUT_MS             1000
#define TRANSFER_MAX_BYTES          (3 + RADIO_FRAME_MAX_BYTES)
#define FRAME_QUEUE_LENGTH          8
#define TASK_STACK_BYTES            4096
#define TASK_PRIORITY               (configMAX_PRIORITIES - 2) /* above every other task of the station */
#define TASK_POLL_MS                1000   /* look at the chip even when DIO1 stayed quiet */

static const radio_profile_t PROFILES[RADIO_PROFILE_COUNT] = {
    [RADIO_PROFILE_LP1_MONITOR] = {
        .name = "lp1_monitor", .mode = "lp1", .frequency_hz = 868100000, .spreading_factor = 9, .bandwidth_khz = 125,
    },
    [RADIO_PROFILE_LP0_DISCOVERY] = {
        .name = "lp0_discovery", .mode = "lp0", .frequency_hz = 869150000, .spreading_factor = 7, .bandwidth_khz = 250,
    },
};

static const board_radio_bus_t *s_bus;
static spi_device_handle_t s_spi;
static QueueHandle_t s_frames;
static TaskHandle_t s_task;
static atomic_int s_wanted = RADIO_PROFILE_LP1_MONITOR;
static atomic_uint s_frame_count, s_crc_errors, s_header_errors, s_dropped;

/* SPI with DMA wants buffers it can reach; one command at a time uses them. */
static DMA_ATTR uint8_t s_tx[TRANSFER_MAX_BYTES + 1];
static DMA_ATTR uint8_t s_rx[TRANSFER_MAX_BYTES + 1];

/* ---- the link to the chip ---- */

/* The chip takes a command only while BUSY is low. */
static esp_err_t wait_while_busy(void)
{
    const int64_t deadline = esp_timer_get_time() + BUSY_TIMEOUT_MS * 1000LL;
    while (gpio_get_level(s_bus->busy) != 0) {
        ESP_RETURN_ON_FALSE(esp_timer_get_time() < deadline, ESP_ERR_TIMEOUT, TAG,
                            "BUSY stays high: no radio, no power, or a wrong pin");
        vTaskDelay(1);
    }
    return ESP_OK;
}

/* One command: `length` bytes of s_tx out and the same number into s_rx, NSS low for all. */
static esp_err_t transfer(size_t length)
{
    ESP_RETURN_ON_FALSE(length <= TRANSFER_MAX_BYTES, ESP_ERR_INVALID_SIZE, TAG, "command too long");
    ESP_RETURN_ON_ERROR(wait_while_busy(), TAG, "before command 0x%02x", s_tx[0]);
    spi_transaction_t transaction = {
        .length = 8 * length,
        .tx_buffer = s_tx,
        .rx_buffer = s_rx,
    };
    return spi_device_polling_transmit(s_spi, &transaction);
}

/* A command with its parameters; nothing is read back. */
static esp_err_t command(uint8_t opcode, const uint8_t *parameters, size_t count)
{
    s_tx[0] = opcode;
    if (count > 0) {
        memcpy(&s_tx[1], parameters, count);
    }
    return transfer(1 + count);
}

/* A command that answers: opcode, one status byte, then `count` bytes, left in s_rx[2..]. */
static esp_err_t query(uint8_t opcode, size_t count)
{
    memset(s_tx, 0, 2 + count);
    s_tx[0] = opcode;
    return transfer(2 + count);
}

static esp_err_t write_register(uint16_t address, const uint8_t *values, size_t count)
{
    s_tx[0] = CMD_WRITE_REGISTER;
    s_tx[1] = address >> 8;
    s_tx[2] = address & 0xFF;
    memcpy(&s_tx[3], values, count);
    return transfer(3 + count);
}

/* The bytes are left in s_rx[4..]. */
static esp_err_t read_register(uint16_t address, size_t count)
{
    memset(s_tx, 0, 4 + count);
    s_tx[0] = CMD_READ_REGISTER;
    s_tx[1] = address >> 8;
    s_tx[2] = address & 0xFF;
    return transfer(4 + count);
}

static esp_err_t bus_init(void)
{
    const gpio_config_t reset_config = {
        .pin_bit_mask = 1ULL << s_bus->reset,
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_set_level(s_bus->reset, 1), TAG, "reset level");
    ESP_RETURN_ON_ERROR(gpio_config(&reset_config), TAG, "reset pin");

    const gpio_config_t busy_config = {
        .pin_bit_mask = 1ULL << s_bus->busy,
        .mode = GPIO_MODE_INPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&busy_config), TAG, "BUSY pin");
    const gpio_config_t dio1_config = {
        .pin_bit_mask = 1ULL << s_bus->dio1,
        .mode = GPIO_MODE_INPUT,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_POSEDGE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&dio1_config), TAG, "DIO1 pin");

    const spi_bus_config_t bus_config = {
        .sclk_io_num = s_bus->sclk,
        .mosi_io_num = s_bus->mosi,
        .miso_io_num = s_bus->miso,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = sizeof(s_tx),
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(s_bus->host, &bus_config, SPI_DMA_CH_AUTO), TAG, "SPI bus");

    const spi_device_interface_config_t device_config = {
        .clock_speed_hz = SPI_HZ,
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
    vTaskDelay(pdMS_TO_TICKS(RESET_MS));
    ESP_RETURN_ON_ERROR(gpio_set_level(s_bus->reset, 1), TAG, "reset high");
    vTaskDelay(pdMS_TO_TICKS(RESET_MS));
    return wait_while_busy();
}

/* ---- reception ---- */

static uint8_t bandwidth_code(uint16_t khz)
{
    switch (khz) {
    case 125:
        return 0x04;
    case 250:
        return 0x05;
    case 500:
        return 0x06;
    default:
        return 0xFF;
    }
}

/* Low data rate optimisation is needed when a symbol lasts 16.38 ms or longer. */
static bool needs_low_data_rate_optimisation(const radio_profile_t *profile)
{
    const uint32_t symbol_us = (1000UL << profile->spreading_factor) / profile->bandwidth_khz;
    return symbol_us >= 16380;
}

/* Once after a reset: the clock, the RF switch and what is the same for every profile. */
static esp_err_t configure_chip(void)
{
    ESP_RETURN_ON_ERROR(command(CMD_SET_STANDBY, (const uint8_t[]){STANDBY_RC}, 1), TAG, "standby");
    /* DIO3 powers the TCXO; the chip waits for it to settle before it uses the clock. */
    ESP_RETURN_ON_ERROR(command(CMD_SET_DIO3_AS_TCXO_CTRL,
                                (const uint8_t[]){TCXO_3V3, (TCXO_STARTUP_STEPS >> 16) & 0xFF,
                                                  (TCXO_STARTUP_STEPS >> 8) & 0xFF, TCXO_STARTUP_STEPS & 0xFF},
                                4),
                        TAG, "TCXO");
    /* The chip calibrated at reset without its TCXO and noted an error; do it again. */
    ESP_RETURN_ON_ERROR(command(CMD_CALIBRATE, (const uint8_t[]){CALIBRATE_ALL}, 1), TAG, "calibrate");
    ESP_RETURN_ON_ERROR(command(CMD_CLEAR_DEVICE_ERRORS, (const uint8_t[]){0x00, 0x00}, 2), TAG, "clear errors");
    ESP_RETURN_ON_ERROR(command(CMD_SET_DIO2_AS_RF_SWITCH, (const uint8_t[]){0x01}, 1), TAG, "RF switch");
    ESP_RETURN_ON_ERROR(command(CMD_SET_PACKET_TYPE, (const uint8_t[]){PACKET_TYPE_LORA}, 1), TAG, "packet type");
    ESP_RETURN_ON_ERROR(command(CMD_CALIBRATE_IMAGE, (const uint8_t[]){IMAGE_863_870_MHZ_LOW, IMAGE_863_870_MHZ_HIGH}, 2),
                        TAG, "image calibration");
    ESP_RETURN_ON_ERROR(command(CMD_SET_BUFFER_BASE_ADDRESS, (const uint8_t[]){0x00, 0x00}, 2), TAG, "buffer base");
    ESP_RETURN_ON_ERROR(write_register(REG_LORA_SYNC_WORD,
                                       (const uint8_t[]){LORA_SYNC_WORD_PUBLIC_HIGH, LORA_SYNC_WORD_PUBLIC_LOW}, 2),
                        TAG, "sync word");
    ESP_RETURN_ON_ERROR(write_register(REG_RX_GAIN, (const uint8_t[]){RX_GAIN_BOOSTED}, 1), TAG, "boosted gain");
    /* The frame events go to DIO1; DIO2 and DIO3 have their own jobs. */
    ESP_RETURN_ON_ERROR(command(CMD_SET_DIO_IRQ_PARAMS,
                                (const uint8_t[]){IRQ_RX_MASK >> 8, IRQ_RX_MASK & 0xFF, IRQ_RX_MASK >> 8,
                                                  IRQ_RX_MASK & 0xFF, 0x00, 0x00, 0x00, 0x00},
                                8),
                        TAG, "interrupts");
    return ESP_OK;
}

/* Set a profile and listen, without end. */
static esp_err_t listen(const radio_profile_t *profile)
{
    const uint8_t bandwidth = bandwidth_code(profile->bandwidth_khz);
    ESP_RETURN_ON_FALSE(bandwidth != 0xFF && profile->spreading_factor >= 7 && profile->spreading_factor <= 12,
                        ESP_ERR_INVALID_ARG, TAG, "profile %s is outside what the radio is set up for", profile->name);

    ESP_RETURN_ON_ERROR(command(CMD_SET_STANDBY, (const uint8_t[]){STANDBY_RC}, 1), TAG, "standby");
    const uint32_t steps = (uint32_t)(((uint64_t)profile->frequency_hz << 25) / XTAL_HZ);
    ESP_RETURN_ON_ERROR(command(CMD_SET_RF_FREQUENCY,
                                (const uint8_t[]){steps >> 24, (steps >> 16) & 0xFF, (steps >> 8) & 0xFF, steps & 0xFF}, 4),
                        TAG, "frequency");
    ESP_RETURN_ON_ERROR(command(CMD_SET_MODULATION_PARAMS,
                                (const uint8_t[]){profile->spreading_factor, bandwidth, LORA_CR_4_5,
                                                  needs_low_data_rate_optimisation(profile) ? 0x01 : 0x00},
                                4),
                        TAG, "modulation");
    /* The length is the longest frame to accept. A longer preamble than set, such as the
       511 symbols of an LP0 wake preamble, is received all the same. */
    ESP_RETURN_ON_ERROR(command(CMD_SET_PACKET_PARAMS,
                                (const uint8_t[]){LORA_PREAMBLE_SYMBOLS >> 8, LORA_PREAMBLE_SYMBOLS & 0xFF,
                                                  LORA_HEADER_EXPLICIT, RADIO_FRAME_MAX_BYTES, LORA_CRC_ON,
                                                  LORA_IQ_STANDARD},
                                6),
                        TAG, "packet");
    /* Datasheet 15.4: with standard IQ, bit 2 of this register must be set. */
    ESP_RETURN_ON_ERROR(read_register(REG_IQ_POLARITY, 1), TAG, "IQ register");
    const uint8_t iq = s_rx[4] | 0x04;
    ESP_RETURN_ON_ERROR(write_register(REG_IQ_POLARITY, &iq, 1), TAG, "IQ register");

    ESP_RETURN_ON_ERROR(command(CMD_CLEAR_IRQ_STATUS, (const uint8_t[]){0xFF, 0xFF}, 2), TAG, "clear interrupts");
    ESP_RETURN_ON_ERROR(command(CMD_SET_RX, (const uint8_t[]){(RX_CONTINUOUS >> 16) & 0xFF, (RX_CONTINUOUS >> 8) & 0xFF,
                                                               RX_CONTINUOUS & 0xFF},
                                3),
                        TAG, "receive");
    ESP_LOGI(TAG, "listening: %s, %lu Hz, SF%u, %u kHz", profile->name, (unsigned long)profile->frequency_hz,
             profile->spreading_factor, profile->bandwidth_khz);
    return ESP_OK;
}

/* Take one frame out of the chip. */
static esp_err_t read_frame(const radio_profile_t *profile, int64_t uptime_us, radio_frame_t *frame)
{
    ESP_RETURN_ON_ERROR(query(CMD_GET_RX_BUFFER_STATUS, 2), TAG, "buffer status");
    const uint8_t size = s_rx[2];
    const uint8_t start = s_rx[3];
    ESP_RETURN_ON_ERROR(query(CMD_GET_PACKET_STATUS, 3), TAG, "packet status");
    const uint8_t rssi_raw = s_rx[2];
    const int8_t snr_raw = (int8_t)s_rx[3];

    /* opcode, offset, one status byte, then the frame */
    memset(s_tx, 0, 3 + size);
    s_tx[0] = CMD_READ_BUFFER;
    s_tx[1] = start;
    ESP_RETURN_ON_ERROR(transfer(3 + size), TAG, "read frame");

    memcpy(frame->data, &s_rx[3], size);
    frame->size = size;
    frame->rssi_dbm = (int16_t)(-(int16_t)rssi_raw / 2);
    /* quarter dB to whole dB, rounded to the nearest */
    frame->snr_db = (int8_t)((snr_raw + (snr_raw >= 0 ? 2 : -2)) / 4);
    frame->uptime_us = uptime_us;
    frame->profile = *profile;
    return ESP_OK;
}

static void IRAM_ATTR dio1_isr(void *arg)
{
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(s_task, &woken);
    portYIELD_FROM_ISR(woken);
}

/* What the chip reports since the last look. */
static esp_err_t handle_events(const radio_profile_t *profile, int64_t uptime_us)
{
    ESP_RETURN_ON_ERROR(query(CMD_GET_IRQ_STATUS, 2), TAG, "interrupt status");
    const uint16_t events = (uint16_t)(s_rx[2] << 8 | s_rx[3]);
    if (events == 0) {
        return ESP_OK;
    }
    ESP_RETURN_ON_ERROR(command(CMD_CLEAR_IRQ_STATUS, (const uint8_t[]){events >> 8, events & 0xFF}, 2), TAG,
                        "clear interrupts");
    if (events & IRQ_HEADER_ERROR) {
        atomic_fetch_add(&s_header_errors, 1);
    }
    if (events & IRQ_CRC_ERROR) {
        atomic_fetch_add(&s_crc_errors, 1);
    }
    if ((events & IRQ_RX_DONE) && !(events & (IRQ_CRC_ERROR | IRQ_HEADER_ERROR))) {
        static radio_frame_t frame; /* too large for the stack; only this task uses it */
        ESP_RETURN_ON_ERROR(read_frame(profile, uptime_us, &frame), TAG, "frame");
        atomic_fetch_add(&s_frame_count, 1);
        /* Never wait for a reader: the radio comes first. */
        if (xQueueSend(s_frames, &frame, 0) != pdTRUE) {
            atomic_fetch_add(&s_dropped, 1);
        }
    }
    return ESP_OK;
}

static void radio_task(void *arg)
{
    int current = -1;
    for (;;) {
        const int wanted = atomic_load(&s_wanted);
        if (wanted != current) {
            ESP_ERROR_CHECK(listen(&PROFILES[wanted]));
            current = wanted;
        }
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(TASK_POLL_MS));
        ESP_ERROR_CHECK(handle_events(&PROFILES[current], esp_timer_get_time()));
    }
}

/* ---- the API ---- */

esp_err_t radio_init(void)
{
    s_bus = board_radio_bus();
    ESP_RETURN_ON_ERROR(bus_init(), TAG, "radio bus");
    ESP_RETURN_ON_ERROR(reset(), TAG, "radio reset");

    ESP_RETURN_ON_ERROR(query(CMD_GET_STATUS, 0), TAG, "radio status");
    const uint8_t status = s_rx[1];
    ESP_RETURN_ON_ERROR(read_register(REG_VERSION_STRING, VERSION_STRING_BYTES), TAG, "radio version");
    char version[VERSION_STRING_BYTES + 1];
    for (size_t i = 0; i < VERSION_STRING_BYTES; i++) {
        const uint8_t byte = s_rx[4 + i];
        version[i] = (byte >= 0x20 && byte < 0x7F) ? (char)byte : (byte == 0 ? ' ' : '.');
    }
    version[VERSION_STRING_BYTES] = '\0';
    ESP_LOGI(TAG, "status 0x%02x (chip mode %d), version string \"%s\"", status, STATUS_CHIP_MODE(status), version);

    /* After a reset the chip is in standby on its RC oscillator. Lines stuck low or high
       give 0x00 or 0xFF, which is neither. */
    ESP_RETURN_ON_FALSE(STATUS_CHIP_MODE(status) == CHIP_MODE_STBY_RC, ESP_ERR_NOT_FOUND, TAG,
                        "no SX126x in standby answers on SPI");
    if (strncmp(version, "SX126", 5) != 0) {
        ESP_LOGW(TAG, "the version string does not start with SX126; note it in the hardware document");
    }
    ESP_LOGI(TAG, "SX126x answers on SPI");
    return ESP_OK;
}

esp_err_t radio_start(radio_profile_id_t profile)
{
    ESP_RETURN_ON_FALSE(s_spi != NULL && s_task == NULL, ESP_ERR_INVALID_STATE, TAG,
                        "radio_start() comes after radio_init(), once");
    ESP_RETURN_ON_FALSE(profile < RADIO_PROFILE_COUNT, ESP_ERR_INVALID_ARG, TAG, "unknown profile");
    ESP_RETURN_ON_ERROR(configure_chip(), TAG, "radio configuration");

    s_frames = xQueueCreate(FRAME_QUEUE_LENGTH, sizeof(radio_frame_t));
    ESP_RETURN_ON_FALSE(s_frames != NULL, ESP_ERR_NO_MEM, TAG, "frame queue");
    atomic_store(&s_wanted, profile);
    ESP_RETURN_ON_FALSE(xTaskCreate(radio_task, "radio", TASK_STACK_BYTES, NULL, TASK_PRIORITY, &s_task) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "radio task");

    ESP_RETURN_ON_ERROR(gpio_install_isr_service(0), TAG, "GPIO interrupts");
    ESP_RETURN_ON_ERROR(gpio_isr_handler_add(s_bus->dio1, dio1_isr, NULL), TAG, "DIO1 interrupt");
    return ESP_OK;
}

esp_err_t radio_set_profile(radio_profile_id_t profile)
{
    ESP_RETURN_ON_FALSE(profile < RADIO_PROFILE_COUNT, ESP_ERR_INVALID_ARG, TAG, "unknown profile");
    ESP_RETURN_ON_FALSE(s_task != NULL, ESP_ERR_INVALID_STATE, TAG, "the radio is not started");
    atomic_store(&s_wanted, profile);
    xTaskNotifyGive(s_task);
    return ESP_OK;
}

const radio_profile_t *radio_profile(void)
{
    return &PROFILES[atomic_load(&s_wanted)];
}

esp_err_t radio_profile_by_name(const char *name, radio_profile_id_t *profile)
{
    for (int i = 0; i < RADIO_PROFILE_COUNT; i++) {
        if (strcmp(name, PROFILES[i].name) == 0 || strcmp(name, PROFILES[i].mode) == 0) {
            *profile = (radio_profile_id_t)i;
            return ESP_OK;
        }
    }
    return ESP_ERR_NOT_FOUND;
}

esp_err_t radio_receive(radio_frame_t *frame, TickType_t wait)
{
    ESP_RETURN_ON_FALSE(s_frames != NULL, ESP_ERR_INVALID_STATE, TAG, "the radio is not started");
    return xQueueReceive(s_frames, frame, wait) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

void radio_counters(radio_counters_t *counters)
{
    counters->frames = atomic_load(&s_frame_count);
    counters->crc_errors = atomic_load(&s_crc_errors);
    counters->header_errors = atomic_load(&s_header_errors);
    counters->dropped = atomic_load(&s_dropped);
}
