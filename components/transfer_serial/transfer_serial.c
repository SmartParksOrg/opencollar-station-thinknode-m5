/*
 * Serial transfer: station lines out over USB serial and a few text commands in.
 *
 * Lines and log output share UART0. A station line starts with '{'; an ESP-IDF log line
 * starts with its level letter, so a host tells them apart by the first character.
 */

#include "transfer_serial.h"

#include <stdio.h>
#include <string.h>

#include "driver/uart.h"
#include "driver/uart_vfs.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static const char *TAG = "serial";

#define CONSOLE_UART        ((uart_port_t)CONFIG_ESP_CONSOLE_UART_NUM)
#define RX_BUFFER_BYTES     256
#define COMMAND_MAX_CHARS   64
#define TASK_STACK_BYTES    3072

static SemaphoreHandle_t s_write_lock;
static transfer_serial_command_t s_on_command;

static void command_task(void *arg)
{
    char line[COMMAND_MAX_CHARS];
    for (;;) {
        if (fgets(line, sizeof(line), stdin) == NULL) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        line[strcspn(line, "\r\n")] = '\0';
        if (line[0] != '\0') {
            s_on_command(line);
        }
    }
}

esp_err_t transfer_serial_init(transfer_serial_command_t on_command)
{
    ESP_RETURN_ON_FALSE(on_command != NULL, ESP_ERR_INVALID_ARG, TAG, "no command handler");
    s_on_command = on_command;
    s_write_lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_write_lock != NULL, ESP_ERR_NO_MEM, TAG, "write lock");

    /* With the driver installed, reading stdin waits for a line and does not spin. */
    ESP_RETURN_ON_ERROR(uart_driver_install(CONSOLE_UART, RX_BUFFER_BYTES, 0, 0, NULL, 0), TAG, "UART driver");
    uart_vfs_dev_use_driver(CONSOLE_UART);
    /* A host may end a line with CR, LF or both. */
    uart_vfs_dev_port_set_rx_line_endings(CONSOLE_UART, ESP_LINE_ENDINGS_CR);
    setvbuf(stdin, NULL, _IONBF, 0);

    ESP_RETURN_ON_FALSE(xTaskCreate(command_task, "serial", TASK_STACK_BYTES, NULL, tskIDLE_PRIORITY + 2, NULL) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "command task");
    return ESP_OK;
}

esp_err_t transfer_serial_write_line(const char *line)
{
    ESP_RETURN_ON_FALSE(s_write_lock != NULL, ESP_ERR_INVALID_STATE, TAG, "transfer_serial_init() comes first");
    xSemaphoreTake(s_write_lock, portMAX_DELAY);
    const int written = fputs(line, stdout);
    fflush(stdout);
    xSemaphoreGive(s_write_lock);
    return written >= 0 ? ESP_OK : ESP_FAIL;
}
