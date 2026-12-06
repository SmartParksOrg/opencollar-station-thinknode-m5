/*
 * Board support for the Elecrow ThinkNode M5: pins, I/O expander, power rails and
 * PCB revision detection. Pin numbers live in this component and nowhere else.
 */

#pragma once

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

/** The PCB revision read by board_init(). */
board_pcb_revision_t board_pcb_revision(void);

#ifdef __cplusplus
}
#endif
