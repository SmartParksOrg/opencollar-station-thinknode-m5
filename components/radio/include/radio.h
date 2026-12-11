/*
 * SX1262 radio: receive only. The radio task is the sole owner of the radio's SPI host.
 *
 * Without CONFIG_STATION_RADIO_TX_ENABLE, which is the default, the command set in radio.c
 * holds only what reception needs: the firmware has no transmit command at all. With the
 * option on, radio_transmit() exists, for the LP0 protocol and nothing else: the station and
 * the test tracker (docs/decisions.md, D13, D23, D41 and D91).
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "sdkconfig.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RADIO_FRAME_MAX_BYTES 255

/** The two things the station listens to in M2. */
typedef enum {
    RADIO_PROFILE_LP1_MONITOR,   /**< LoRaWAN uplinks on one channel: 868.1 MHz, SF9, 125 kHz */
    RADIO_PROFILE_LP0_DISCOVERY, /**< The LP0 discovery channel: 869.15 MHz, SF7, 250 kHz */
    RADIO_PROFILE_COUNT,
} radio_profile_id_t;

/** What the radio is set to. Sync word, header and CRC are the same for every setting. */
typedef struct {
    const char *name;         /**< "lp1_monitor", "lp0_discovery", "lp0_station" or "lp0_tracker" */
    const char *mode;         /**< "lp1" or "lp0", as written in a station line */
    uint32_t frequency_hz;
    uint8_t spreading_factor; /**< 5 to 12 */
    uint16_t bandwidth_khz;   /**< 125, 250 or 500 */
    uint8_t coding_rate;      /**< 1 to 4 for 4/5 to 4/8 */
    uint16_t preamble_symbols;
    bool iq_inverted;
} radio_profile_t;

/** What the radio task reports. */
typedef enum {
    RADIO_EVENT_FRAME,   /**< a frame was received */
    RADIO_EVENT_TX_DONE, /**< a transmission asked for with radio_transmit() has ended */
    RADIO_EVENT_TX_FAILED, /**< it was not sent: too late for its time, or the radio did not finish */
} radio_event_t;

/** One received frame with a correct CRC, exactly as it came off the air; or the end of a transmission. */
typedef struct {
    radio_event_t event;
    uint8_t data[RADIO_FRAME_MAX_BYTES];
    uint8_t size;
    int16_t rssi_dbm;         /**< of the packet, whole dBm */
    int8_t snr_db;            /**< whole dB, rounded */
    int64_t uptime_us;        /**< when the radio signalled the end of the frame, or of the transmission */
    radio_profile_t profile;  /**< what the radio was set to */
} radio_frame_t;

/** Counters since start, for the log and later the status screen. */
typedef struct {
    uint32_t frames;
    uint32_t crc_errors;
    uint32_t header_errors;
    uint32_t dropped; /**< received but not taken in time by radio_receive() */
} radio_counters_t;

/**
 * Reset the SX1262 and prove that it answers on SPI. Call after board_init(), once.
 *
 * Returns ESP_ERR_TIMEOUT when BUSY stays high and ESP_ERR_NOT_FOUND when what answers
 * is not an SX126x in standby.
 */
esp_err_t radio_init(void);

/**
 * Start continuous reception in a profile. Creates the radio task, which from then on is
 * the only code that talks to the chip. Call once, after radio_init().
 */
esp_err_t radio_start(radio_profile_id_t profile);

/** Change the profile. The radio task applies it between two frames. */
esp_err_t radio_set_profile(radio_profile_id_t profile);

/**
 * Listen without end on a setting of the caller's own, as the LP0 station does on its
 * discovery channel and its offload channel. `setting` is copied.
 */
esp_err_t radio_listen(const radio_profile_t *setting);

/**
 * Listen as radio_listen() does, but with the radio asleep most of the time: it listens for
 * `listen_ms`, sleeps for `sleep_ms`, and stays awake when it hears a preamble. Only a frame
 * whose preamble is longer than one such cycle is sure to be heard, as the wake preamble of
 * an LP0 DISCOVER is. The two times together are at most four seconds.
 */
esp_err_t radio_listen_cycled(const radio_profile_t *setting, uint16_t listen_ms, uint16_t sleep_ms);

#if CONFIG_STATION_RADIO_TX_ENABLE
/** The power of the next transmissions, in dBm, from -9 to 22. Starts at CONFIG_STATION_LP0_TX_POWER_DBM. */
esp_err_t radio_set_tx_power(int8_t power_dbm);

/**
 * Send one frame at `at_uptime_us` on the clock of esp_timer_get_time(), with the power of
 * radio_set_tx_power(). Reception stops for it. The result comes through
 * radio_receive() as RADIO_EVENT_TX_DONE or RADIO_EVENT_TX_FAILED; after it the radio is in
 * standby until the next radio_listen().
 *
 * For the LP0 protocol only: the station and the test tracker. Nothing transmits on LP1.
 */
esp_err_t radio_transmit(const radio_profile_t *setting, const uint8_t *frame, size_t length, int64_t at_uptime_us);
#endif

/** The profile the radio is set to, or was last asked for. */
const radio_profile_t *radio_profile(void);

/** A profile by its name ("lp1_monitor", "lp0_discovery") or its mode ("lp1", "lp0"). */
esp_err_t radio_profile_by_name(const char *name, radio_profile_id_t *profile);

/** Wait for the next frame or transmission result. Returns ESP_ERR_TIMEOUT when none came in time. */
esp_err_t radio_receive(radio_frame_t *frame, TickType_t wait);

void radio_counters(radio_counters_t *counters);

#ifdef __cplusplus
}
#endif
