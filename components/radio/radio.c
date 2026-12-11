/*
 * SX1262 radio: receive only.
 *
 * Written from the SX1261/2 datasheet (DS.SX1261-2.W.APP). Receives and transmits on units A and B.
 *
 * In the default build the command set below is what continuous LoRa reception needs and
 * nothing more: no SetTx, no PA configuration, no write to the data buffer. Such a firmware
 * cannot make the chip transmit. The transmit commands are compiled only with
 * CONFIG_STATION_RADIO_TX_ENABLE, and are reached only through radio_transmit().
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
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "board.h"

static const char *TAG = "radio";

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
#define CMD_SET_RX_DUTY_CYCLE        0x94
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
#if CONFIG_STATION_RADIO_TX_ENABLE
/* Transmit, for the LP0 station protocol only. */
#define CMD_WRITE_BUFFER            0x0E
#define CMD_SET_TX                  0x83
#define CMD_SET_TX_PARAMS           0x8E
#define CMD_SET_PA_CONFIG           0x95
#define REG_TX_MODULATION           0x0889
#define REG_TX_CLAMP                0x08D8
#define REG_OCP                     0x08E7
#define IRQ_TX_DONE                 0x0001
#define IRQ_TIMEOUT                 0x0200
#define PA_RAMP_200_US              0x04
#define OCP_140_MA                  0x38
#define TX_TIMEOUT_STEPS            (10u * 64000u) /* 10 s in steps of 15.625 us */
#define TX_LATE_US                  20000          /* a frame this late for its slot is not sent */
#define TX_PREPARE_US               3000           /* the last stretch before the time is waited out busy */
#endif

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
#if CONFIG_STATION_RADIO_TX_ENABLE
#define IRQ_MASK                    (IRQ_RX_MASK | IRQ_TX_DONE | IRQ_TIMEOUT)
#else
#define IRQ_MASK                    IRQ_RX_MASK
#endif

#define STANDBY_RC                  0x00
#define PACKET_TYPE_LORA            0x01
#define TCXO_3V3                    0x07
#define TCXO_STARTUP_STEPS          320    /* 5 ms in steps of 15.625 us */
#define CALIBRATE_ALL               0x7F
#define LORA_CR_4_5                 0x01
#define LORA_HEADER_EXPLICIT        0x00
#define LORA_CRC_ON                 0x01
#define LORA_IQ_STANDARD            0x00
#define LORA_IQ_INVERTED            0x01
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
        .coding_rate = 1, .preamble_symbols = LORA_PREAMBLE_SYMBOLS,
    },
    [RADIO_PROFILE_LP0_DISCOVERY] = {
        .name = "lp0_discovery", .mode = "lp0", .frequency_hz = 869150000, .spreading_factor = 7, .bandwidth_khz = 250,
        .coding_rate = 1, .preamble_symbols = LORA_PREAMBLE_SYMBOLS,
    },
};

static const board_radio_bus_t *s_bus;
static spi_device_handle_t s_spi;
static QueueHandle_t s_frames;
static TaskHandle_t s_task;
static SemaphoreHandle_t s_request_lock;
/* When DIO1 last rose. 64 bits on a 32-bit chip: read and written under a spinlock. */
static portMUX_TYPE s_dio1_lock = portMUX_INITIALIZER_UNLOCKED;
static int64_t s_dio1_at_us;

static int64_t dio1_time_us(void)
{
    portENTER_CRITICAL(&s_dio1_lock);
    const int64_t at_us = s_dio1_at_us;
    portEXIT_CRITICAL(&s_dio1_lock);
    return at_us;
}

/* What the radio task is asked to do next. Written under s_request_lock, taken by the task. */
static struct {
    bool listen_pending;
    radio_profile_t listen;
    uint16_t listen_ms; /* both zero: listen without end */
    uint16_t sleep_ms;
#if CONFIG_STATION_RADIO_TX_ENABLE
    bool transmit_pending;
    radio_profile_t transmit;
    uint8_t frame[RADIO_FRAME_MAX_BYTES];
    size_t length;
    int64_t at_us;
#endif
} s_request;
static radio_profile_t s_current; /* what the chip is set to; the radio task's own */
#if CONFIG_STATION_RADIO_TX_ENABLE
static atomic_int s_tx_power_dbm = CONFIG_STATION_LP0_TX_POWER_DBM;
#endif
static bool s_cycled;             /* the chip sleeps between listens and must be woken for a command */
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
    ESP_RETURN_ON_ERROR(command(CMD_SET_BUFFER_BASE_ADDRESS, (const uint8_t[]){0x00, 0x00}, 2), TAG, "buffer base");
    ESP_RETURN_ON_ERROR(write_register(REG_LORA_SYNC_WORD,
                                       (const uint8_t[]){LORA_SYNC_WORD_PUBLIC_HIGH, LORA_SYNC_WORD_PUBLIC_LOW}, 2),
                        TAG, "sync word");
    ESP_RETURN_ON_ERROR(write_register(REG_RX_GAIN, (const uint8_t[]){RX_GAIN_BOOSTED}, 1), TAG, "boosted gain");
    /* The frame events go to DIO1; DIO2 and DIO3 have their own jobs. */
    ESP_RETURN_ON_ERROR(command(CMD_SET_DIO_IRQ_PARAMS,
                                (const uint8_t[]){IRQ_MASK >> 8, IRQ_MASK & 0xFF, IRQ_MASK >> 8, IRQ_MASK & 0xFF, 0x00,
                                                  0x00, 0x00, 0x00},
                                8),
                        TAG, "interrupts");
    return ESP_OK;
}

/*
 * A chip that sleeps between listens holds BUSY high and takes no command. A falling edge
 * on NSS wakes it; the bytes that come with it are lost, and BUSY falls when it is ready.
 */
static esp_err_t wake(void)
{
    if (!s_cycled) {
        return ESP_OK;
    }
    s_cycled = false;
    const uint8_t nothing[1] = {CMD_GET_STATUS};
    spi_transaction_t transaction = {.length = 8, .tx_buffer = nothing};
    ESP_RETURN_ON_ERROR(spi_device_polling_transmit(s_spi, &transaction), TAG, "wake");
    return wait_while_busy();
}

/*
 * The chip rejects the mirror image of a signal best when it was calibrated for the band in
 * use. The two bytes per band are those of the datasheet, section 9.2.1.
 */
static esp_err_t calibrate_image(uint32_t frequency_hz)
{
    static const struct {
        uint32_t from_hz, to_hz;
        uint8_t low, high;
    } BANDS[] = {
        {430000000, 440000000, 0x6B, 0x6F}, {470000000, 510000000, 0x75, 0x81}, {779000000, 787000000, 0xC1, 0xC5},
        {863000000, 870000000, 0xD7, 0xDB}, {902000000, 928000000, 0xE1, 0xE9},
    };
    static uint8_t s_calibrated_low;
    /* Outside the listed bands: the pair for the 4 MHz steps around the frequency itself. */
    uint8_t low = (uint8_t)(frequency_hz / 4000000u);
    uint8_t high = (uint8_t)(low + 1u);
    for (size_t i = 0; i < sizeof(BANDS) / sizeof(BANDS[0]); i++) {
        if (frequency_hz >= BANDS[i].from_hz && frequency_hz <= BANDS[i].to_hz) {
            low = BANDS[i].low;
            high = BANDS[i].high;
        }
    }
    if (low == s_calibrated_low) {
        return ESP_OK;
    }
    ESP_RETURN_ON_ERROR(command(CMD_CALIBRATE_IMAGE, (const uint8_t[]){low, high}, 2), TAG, "image calibration");
    s_calibrated_low = low;
    return ESP_OK;
}

/* Frequency, modulation and packet shape of a setting; the chip is left in standby. */
static esp_err_t apply_setting(const radio_profile_t *profile, uint8_t payload_bytes)
{
    ESP_RETURN_ON_ERROR(wake(), TAG, "wake");
    const uint8_t bandwidth = bandwidth_code(profile->bandwidth_khz);
    ESP_RETURN_ON_FALSE(bandwidth != 0xFF && profile->spreading_factor >= 5 && profile->spreading_factor <= 12 &&
                            profile->coding_rate >= 1 && profile->coding_rate <= 4 && profile->preamble_symbols > 0,
                        ESP_ERR_INVALID_ARG, TAG, "setting %s is outside what the radio is set up for", profile->name);

    ESP_RETURN_ON_ERROR(command(CMD_SET_STANDBY, (const uint8_t[]){STANDBY_RC}, 1), TAG, "standby");
    ESP_RETURN_ON_ERROR(calibrate_image(profile->frequency_hz), TAG, "image calibration");
    const uint32_t steps = (uint32_t)(((uint64_t)profile->frequency_hz << 25) / XTAL_HZ);
    ESP_RETURN_ON_ERROR(command(CMD_SET_RF_FREQUENCY,
                                (const uint8_t[]){steps >> 24, (steps >> 16) & 0xFF, (steps >> 8) & 0xFF, steps & 0xFF}, 4),
                        TAG, "frequency");
    ESP_RETURN_ON_ERROR(command(CMD_SET_MODULATION_PARAMS,
                                (const uint8_t[]){profile->spreading_factor, bandwidth, profile->coding_rate,
                                                  needs_low_data_rate_optimisation(profile) ? 0x01 : 0x00},
                                4),
                        TAG, "modulation");
    /* For reception the length is the longest frame to accept. A longer preamble than set,
       such as the 511 symbols of an LP0 wake preamble, is received all the same. */
    ESP_RETURN_ON_ERROR(command(CMD_SET_PACKET_PARAMS,
                                (const uint8_t[]){profile->preamble_symbols >> 8, profile->preamble_symbols & 0xFF,
                                                  LORA_HEADER_EXPLICIT, payload_bytes, LORA_CRC_ON,
                                                  profile->iq_inverted ? LORA_IQ_INVERTED : LORA_IQ_STANDARD},
                                6),
                        TAG, "packet");
    /* Datasheet 15.4: bit 2 of this register is set for standard IQ and cleared for inverted. */
    ESP_RETURN_ON_ERROR(read_register(REG_IQ_POLARITY, 1), TAG, "IQ register");
    const uint8_t iq = profile->iq_inverted ? (uint8_t)(s_rx[4] & ~0x04) : (uint8_t)(s_rx[4] | 0x04);
    ESP_RETURN_ON_ERROR(write_register(REG_IQ_POLARITY, &iq, 1), TAG, "IQ register");
    s_current = *profile;
    return ESP_OK;
}

/* Start receiving on the setting the chip has: without end, or asleep between listens. */
static esp_err_t start_receiving(uint16_t listen_ms, uint16_t sleep_ms)
{
    ESP_RETURN_ON_ERROR(command(CMD_CLEAR_IRQ_STATUS, (const uint8_t[]){0xFF, 0xFF}, 2), TAG, "clear interrupts");
    if (listen_ms == 0 || sleep_ms == 0) {
        return command(CMD_SET_RX, (const uint8_t[]){(RX_CONTINUOUS >> 16) & 0xFF, (RX_CONTINUOUS >> 8) & 0xFF,
                                                     RX_CONTINUOUS & 0xFF},
                       3);
    }
    /* Both times in steps of 15.625 us. On a preamble the chip stays awake by itself, for
       twice the listening time plus the sleeping time, until it has the frame's header. */
    const uint32_t listen_steps = (uint32_t)listen_ms * 64u;
    const uint32_t sleep_steps = (uint32_t)sleep_ms * 64u;
    ESP_RETURN_ON_ERROR(command(CMD_SET_RX_DUTY_CYCLE,
                                (const uint8_t[]){(listen_steps >> 16) & 0xFF, (listen_steps >> 8) & 0xFF,
                                                  listen_steps & 0xFF, (sleep_steps >> 16) & 0xFF,
                                                  (sleep_steps >> 8) & 0xFF, sleep_steps & 0xFF},
                                6),
                        TAG, "cycled receive");
    s_cycled = true;
    return ESP_OK;
}

/* Set a profile and listen. */
static esp_err_t listen(const radio_profile_t *profile, uint16_t listen_ms, uint16_t sleep_ms)
{
    ESP_RETURN_ON_ERROR(apply_setting(profile, RADIO_FRAME_MAX_BYTES), TAG, "setting");
    ESP_RETURN_ON_ERROR(start_receiving(listen_ms, sleep_ms), TAG, "receive");
    if (listen_ms != 0 && sleep_ms != 0) {
        ESP_LOGI(TAG, "listening: %s, %lu Hz, SF%u, %u kHz, %u ms in every %u", profile->name,
                 (unsigned long)profile->frequency_hz, profile->spreading_factor, profile->bandwidth_khz, listen_ms,
                 listen_ms + sleep_ms);
    } else {
        ESP_LOGI(TAG, "listening: %s, %lu Hz, SF%u, %u kHz", profile->name, (unsigned long)profile->frequency_hz,
                 profile->spreading_factor, profile->bandwidth_khz);
    }
    return ESP_OK;
}

/* Take one frame out of the chip. */
static esp_err_t read_frame(int64_t uptime_us, radio_frame_t *frame)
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

    frame->event = RADIO_EVENT_FRAME;
    memcpy(frame->data, &s_rx[3], size);
    frame->size = size;
    frame->rssi_dbm = (int16_t)(-(int16_t)rssi_raw / 2);
    /* quarter dB to whole dB, rounded to the nearest */
    frame->snr_db = (int8_t)((snr_raw + (snr_raw >= 0 ? 2 : -2)) / 4);
    frame->uptime_us = uptime_us;
    frame->profile = s_current;
    return ESP_OK;
}

static void IRAM_ATTR dio1_isr(void *arg)
{
    /* The edge of DIO1 is the end of the frame; both sides of an LP0 visit count from it. */
    const int64_t now_us = esp_timer_get_time();
    portENTER_CRITICAL_ISR(&s_dio1_lock);
    s_dio1_at_us = now_us;
    portEXIT_CRITICAL_ISR(&s_dio1_lock);
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(s_task, &woken);
    portYIELD_FROM_ISR(woken);
}

/* Hand an event to the reader. Never wait for it: the radio comes first. */
static void report(const radio_frame_t *event)
{
    if (xQueueSend(s_frames, event, 0) != pdTRUE) {
        atomic_fetch_add(&s_dropped, 1);
    }
}

/* What the chip reports since the last look. */
static esp_err_t handle_events(void)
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
        ESP_RETURN_ON_ERROR(read_frame(dio1_time_us(), &frame), TAG, "frame");
        atomic_fetch_add(&s_frame_count, 1);
        report(&frame);
    }
    return ESP_OK;
}

#if CONFIG_STATION_RADIO_TX_ENABLE
/*
 * Send one frame at its time. Everything is prepared first, so that at the time only the
 * command to transmit is left. Returns when the chip has finished or given up.
 */
static esp_err_t transmit(const radio_profile_t *profile, const uint8_t *frame, size_t length, int64_t at_us,
                          radio_event_t *result, int64_t *done_us)
{
    *result = RADIO_EVENT_TX_FAILED;
    ESP_RETURN_ON_ERROR(apply_setting(profile, (uint8_t)length), TAG, "setting");
    /* SX1262 power amplifier for up to +22 dBm, with its current limit (datasheet 13.1.14). */
    ESP_RETURN_ON_ERROR(command(CMD_SET_PA_CONFIG, (const uint8_t[]){0x04, 0x07, 0x00, 0x01}, 4), TAG, "PA");
    ESP_RETURN_ON_ERROR(write_register(REG_OCP, (const uint8_t[]){OCP_140_MA}, 1), TAG, "current limit");
    ESP_RETURN_ON_ERROR(command(CMD_SET_TX_PARAMS,
                                (const uint8_t[]){(uint8_t)(int8_t)atomic_load(&s_tx_power_dbm), PA_RAMP_200_US}, 2),
                        TAG, "power");
    /* Datasheet 15.1 and 15.2: two registers the chip needs corrected before it sends. */
    ESP_RETURN_ON_ERROR(read_register(REG_TX_MODULATION, 1), TAG, "modulation register");
    const uint8_t modulation = profile->bandwidth_khz == 500 ? (uint8_t)(s_rx[4] & ~0x04) : (uint8_t)(s_rx[4] | 0x04);
    ESP_RETURN_ON_ERROR(write_register(REG_TX_MODULATION, &modulation, 1), TAG, "modulation register");
    ESP_RETURN_ON_ERROR(read_register(REG_TX_CLAMP, 1), TAG, "clamp register");
    const uint8_t clamp = s_rx[4] | 0x1E;
    ESP_RETURN_ON_ERROR(write_register(REG_TX_CLAMP, &clamp, 1), TAG, "clamp register");

    s_tx[0] = CMD_WRITE_BUFFER;
    s_tx[1] = 0x00;
    memcpy(&s_tx[2], frame, length);
    ESP_RETURN_ON_ERROR(transfer(2 + length), TAG, "write frame");
    ESP_RETURN_ON_ERROR(command(CMD_CLEAR_IRQ_STATUS, (const uint8_t[]){0xFF, 0xFF}, 2), TAG, "clear interrupts");
    ulTaskNotifyTake(pdTRUE, 0);

    /* Sleep up to shortly before the time, then wait the rest out. */
    int64_t wait_us = at_us - esp_timer_get_time();
    if (wait_us < -TX_LATE_US) {
        ESP_LOGW(TAG, "a frame is %lld ms late for its slot and is not sent", (long long)(-wait_us / 1000));
        return ESP_OK;
    }
    if (wait_us > TX_PREPARE_US) {
        vTaskDelay(pdMS_TO_TICKS((wait_us - TX_PREPARE_US) / 1000));
    }
    while (esp_timer_get_time() < at_us) {
    }
    ESP_RETURN_ON_ERROR(command(CMD_SET_TX, (const uint8_t[]){(TX_TIMEOUT_STEPS >> 16) & 0xFF,
                                                               (TX_TIMEOUT_STEPS >> 8) & 0xFF, TX_TIMEOUT_STEPS & 0xFF},
                                3),
                        TAG, "transmit");

    /* The chip raises DIO1 when the frame is out, or when its own timeout ends. */
    const int64_t give_up_us = esp_timer_get_time() + 11 * 1000000LL;
    uint16_t events = 0;
    while (events == 0 && esp_timer_get_time() < give_up_us) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
        ESP_RETURN_ON_ERROR(query(CMD_GET_IRQ_STATUS, 2), TAG, "interrupt status");
        events = (uint16_t)(s_rx[2] << 8 | s_rx[3]) & (IRQ_TX_DONE | IRQ_TIMEOUT);
    }
    *done_us = dio1_time_us();
    ESP_RETURN_ON_ERROR(command(CMD_CLEAR_IRQ_STATUS, (const uint8_t[]){0xFF, 0xFF}, 2), TAG, "clear interrupts");
    ESP_RETURN_ON_ERROR(command(CMD_SET_STANDBY, (const uint8_t[]){STANDBY_RC}, 1), TAG, "standby");
    if (events & IRQ_TX_DONE) {
        *result = RADIO_EVENT_TX_DONE;
    } else {
        ESP_LOGE(TAG, "the radio did not finish a transmission");
    }
    return ESP_OK;
}
#endif

static void radio_task(void *arg)
{
    for (;;) {
        /* Take what was asked for. A transmission goes before a new listening setting. */
        static radio_profile_t setting;
        static uint16_t listen_ms, sleep_ms;
        bool do_listen = false;
        xSemaphoreTake(s_request_lock, portMAX_DELAY);
#if CONFIG_STATION_RADIO_TX_ENABLE
        static uint8_t frame[RADIO_FRAME_MAX_BYTES];
        size_t length = 0;
        int64_t at_us = 0;
        const bool do_transmit = s_request.transmit_pending;
        if (do_transmit) {
            setting = s_request.transmit;
            length = s_request.length;
            at_us = s_request.at_us;
            memcpy(frame, s_request.frame, length);
            s_request.transmit_pending = false;
        } else
#endif
        if (s_request.listen_pending) {
            setting = s_request.listen;
            listen_ms = s_request.listen_ms;
            sleep_ms = s_request.sleep_ms;
            s_request.listen_pending = false;
            do_listen = true;
        }
        xSemaphoreGive(s_request_lock);

#if CONFIG_STATION_RADIO_TX_ENABLE
        if (do_transmit) {
            static radio_frame_t event;
            event.size = 0;
            event.profile = setting;
            event.uptime_us = 0;
            ESP_ERROR_CHECK(transmit(&setting, frame, length, at_us, &event.event, &event.uptime_us));
            report(&event);
            continue;
        }
#endif
        if (do_listen) {
            ESP_ERROR_CHECK(listen(&setting, listen_ms, sleep_ms));
        }
        const bool signalled = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(TASK_POLL_MS)) != 0;
        if (s_cycled) {
            /* A sleeping chip is left alone until it signals; then it is in standby with a
               frame or an error, and goes back to its cycle afterwards. */
            if (signalled && gpio_get_level(s_bus->dio1) != 0) {
                ESP_ERROR_CHECK(wake());
                ESP_ERROR_CHECK(handle_events());
                ESP_ERROR_CHECK(start_receiving(listen_ms, sleep_ms));
            }
            continue;
        }
        ESP_ERROR_CHECK(handle_events());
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
    s_request_lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_request_lock != NULL, ESP_ERR_NO_MEM, TAG, "request lock");
    s_request.listen = PROFILES[profile];
    s_request.listen_pending = true;
    ESP_RETURN_ON_FALSE(xTaskCreate(radio_task, "radio", TASK_STACK_BYTES, NULL, TASK_PRIORITY, &s_task) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "radio task");

    ESP_RETURN_ON_ERROR(gpio_install_isr_service(0), TAG, "GPIO interrupts");
    ESP_RETURN_ON_ERROR(gpio_isr_handler_add(s_bus->dio1, dio1_isr, NULL), TAG, "DIO1 interrupt");
    return ESP_OK;
}

esp_err_t radio_listen(const radio_profile_t *setting)
{
    return radio_listen_cycled(setting, 0, 0);
}

esp_err_t radio_listen_cycled(const radio_profile_t *setting, uint16_t listen_ms, uint16_t sleep_ms)
{
    ESP_RETURN_ON_FALSE(setting != NULL && (uint32_t)listen_ms + sleep_ms <= 4000, ESP_ERR_INVALID_ARG, TAG,
                        "no setting, or a cycle that is too long");
    ESP_RETURN_ON_FALSE(s_task != NULL, ESP_ERR_INVALID_STATE, TAG, "the radio is not started");
    xSemaphoreTake(s_request_lock, portMAX_DELAY);
    s_request.listen = *setting;
    s_request.listen_ms = listen_ms;
    s_request.sleep_ms = sleep_ms;
    s_request.listen_pending = true;
    xSemaphoreGive(s_request_lock);
    xTaskNotifyGive(s_task);
    return ESP_OK;
}

esp_err_t radio_set_profile(radio_profile_id_t profile)
{
    ESP_RETURN_ON_FALSE(profile < RADIO_PROFILE_COUNT, ESP_ERR_INVALID_ARG, TAG, "unknown profile");
    return radio_listen(&PROFILES[profile]);
}

#if CONFIG_STATION_RADIO_TX_ENABLE
esp_err_t radio_set_tx_power(int8_t power_dbm)
{
    ESP_RETURN_ON_FALSE(power_dbm >= -9 && power_dbm <= 22, ESP_ERR_INVALID_ARG, TAG, "power outside -9 to 22 dBm");
    atomic_store(&s_tx_power_dbm, power_dbm);
    return ESP_OK;
}

esp_err_t radio_transmit(const radio_profile_t *setting, const uint8_t *frame, size_t length, int64_t at_uptime_us)
{
    ESP_RETURN_ON_FALSE(setting != NULL && frame != NULL && length > 0 && length <= RADIO_FRAME_MAX_BYTES,
                        ESP_ERR_INVALID_ARG, TAG, "no frame to send");
    ESP_RETURN_ON_FALSE(s_task != NULL, ESP_ERR_INVALID_STATE, TAG, "the radio is not started");
    xSemaphoreTake(s_request_lock, portMAX_DELAY);
    s_request.transmit = *setting;
    memcpy(s_request.frame, frame, length);
    s_request.length = length;
    s_request.at_us = at_uptime_us;
    s_request.transmit_pending = true;
    /* What the radio listened to is over; the caller says what comes after the transmission. */
    s_request.listen_pending = false;
    xSemaphoreGive(s_request_lock);
    xTaskNotifyGive(s_task);
    return ESP_OK;
}
#endif

const radio_profile_t *radio_profile(void)
{
    /* The last setting asked for; read by other tasks for the log only. */
    return &s_request.listen;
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
