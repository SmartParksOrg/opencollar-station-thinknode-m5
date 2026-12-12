/*
 * Bluetooth LE transport for the station's commands, see transfer_ble.h.
 *
 * The service is the "Nordic UART Service" that many tools and browsers know: the host
 * writes lines to one characteristic and gets reply lines as notifications on the other.
 * A line may come in several writes and go out in several notifications; a newline ends it.
 *
 * The stack's own task only collects the bytes of a line. A task of this component carries
 * the command out and sends the reply (docs/decisions.md, D109): a reply longer than the
 * stack's buffers leaves only while the stack's task is free to send, and a command may
 * take its time, as an erase of flash does.
 */

#include "transfer_ble.h"

#include <stdio.h>
#include <string.h>

#include "esp_check.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#include "ble_code.h"
#include "capture.h"

static const char *TAG = "ble";

#define LINE_MAX_CHARS  640
#define NOTIFY_RETRIES  50
#define LINES_WAITING   2
#define COMMAND_TASK_STACK_BYTES 4096

/* 6E400001-B5A3-F393-E0A9-E50E24DCCA9E and its two characteristics. */
static const ble_uuid128_t SERVICE_UUID = BLE_UUID128_INIT(0x9E, 0xCA, 0xDC, 0x24, 0x0E, 0xE5, 0xA9, 0xE0, 0x93, 0xF3,
                                                           0xA3, 0xB5, 0x01, 0x00, 0x40, 0x6E);
static const ble_uuid128_t RX_UUID = BLE_UUID128_INIT(0x9E, 0xCA, 0xDC, 0x24, 0x0E, 0xE5, 0xA9, 0xE0, 0x93, 0xF3, 0xA3,
                                                      0xB5, 0x02, 0x00, 0x40, 0x6E);
static const ble_uuid128_t TX_UUID = BLE_UUID128_INIT(0x9E, 0xCA, 0xDC, 0x24, 0x0E, 0xE5, 0xA9, 0xE0, 0x93, 0xF3, 0xA3,
                                                      0xB5, 0x03, 0x00, 0x40, 0x6E);

static transfer_ble_line_t s_on_line;
static transfer_ble_code_t s_on_code;
static ble_code_t s_gate;
static bool s_unlocked;      /* the connected host gave the code */
static bool s_close_request; /* too many wrong codes: switch off at the next tick */
static bool s_on;
static bool s_synced;
static int64_t s_off_at_us;
static uint8_t s_address_type;
static uint16_t s_connection = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_tx_handle;
static char s_line[LINE_MAX_CHARS];
static size_t s_line_length;
static QueueHandle_t s_lines;      /* complete lines, from the stack's task to the command task */
static SemaphoreHandle_t s_stack; /* held while the stack is used or stopped from outside its own task */

/* What the host writes: bytes of a line. */
static int on_write(uint16_t connection, uint16_t attribute, struct ble_gatt_access_ctxt *context, void *arg)
{
    uint8_t bytes[256];
    uint16_t length = 0;
    if (ble_hs_mbuf_to_flat(context->om, bytes, sizeof(bytes), &length) != 0) {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    for (uint16_t i = 0; i < length; i++) {
        if (bytes[i] == '\n' || bytes[i] == '\r') {
            if (s_line_length > 0) {
                s_line[s_line_length] = '\0';
                s_line_length = 0;
                /* A host sends its next line after the reply; one that does not is asked again. */
                if (xQueueSend(s_lines, s_line, 0) != pdTRUE) {
                    ESP_LOGW(TAG, "a line from the host was dropped: the one before is still worked on");
                }
            }
        } else if (s_line_length < sizeof(s_line) - 1) {
            s_line[s_line_length++] = (char)bytes[i];
        } else {
            s_line_length = 0; /* too long to be a line of the protocol: drop it */
        }
    }
    return 0;
}

static int on_read_nothing(uint16_t connection, uint16_t attribute, struct ble_gatt_access_ctxt *context, void *arg)
{
    return BLE_ATT_ERR_READ_NOT_PERMITTED;
}

static const struct ble_gatt_svc_def SERVICES[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &SERVICE_UUID.u,
        .characteristics =
            (struct ble_gatt_chr_def[]){
                {
                    .uuid = &RX_UUID.u,
                    .access_cb = on_write,
                    .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
                },
                {
                    .uuid = &TX_UUID.u,
                    .access_cb = on_read_nothing,
                    .val_handle = &s_tx_handle,
                    .flags = BLE_GATT_CHR_F_NOTIFY,
                },
                {0},
            },
    },
    {0},
};

static void advertise(void);

static int on_gap_event(struct ble_gap_event *event, void *arg)
{
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status != 0) {
            advertise();
            break;
        }
        /* A new host is locked until it gives the code on the screen. */
        s_unlocked = false;
        s_connection = event->connect.conn_handle;
        s_line_length = 0;
        xQueueReset(s_lines);
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        s_connection = BLE_HS_CONN_HANDLE_NONE;
        if (s_on && s_unlocked) {
            s_on_code(true, s_gate.code); /* the next host needs the code again */
        }
        s_unlocked = false;
        if (s_on) {
            advertise();
        }
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        if (s_on) {
            advertise();
        }
        break;
    default:
        break;
    }
    return 0;
}

static void advertise(void)
{
    struct ble_hs_adv_fields fields = {0};
    const char *name = ble_svc_gap_device_name();
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.name = (const uint8_t *)name;
    fields.name_len = (uint8_t)strlen(name);
    fields.name_is_complete = 1;
    struct ble_hs_adv_fields response = {0};
    response.uuids128 = &SERVICE_UUID;
    response.num_uuids128 = 1;
    response.uuids128_is_complete = 1;
    struct ble_gap_adv_params parameters = {.conn_mode = BLE_GAP_CONN_MODE_UND, .disc_mode = BLE_GAP_DISC_MODE_GEN};
    if (ble_gap_adv_set_fields(&fields) != 0 || ble_gap_adv_rsp_set_fields(&response) != 0 ||
        ble_gap_adv_start(s_address_type, NULL, BLE_HS_FOREVER, &parameters, on_gap_event, NULL) != 0) {
        ESP_LOGW(TAG, "the station could not make itself visible");
    }
}

static void on_sync(void)
{
    if (ble_hs_util_ensure_addr(0) != 0 || ble_hs_id_infer_auto(0, &s_address_type) != 0) {
        ESP_LOGE(TAG, "no Bluetooth address");
        return;
    }
    s_synced = true;
    advertise();
}

static void host_task(void *arg)
{
    nimble_port_run(); /* returns when Bluetooth is switched off */
    nimble_port_freertos_deinit();
}

/* Carries out the lines of a host, one after the other, outside the stack's own task. */
static void command_task(void *arg)
{
    static char line[LINE_MAX_CHARS];
    for (;;) {
        if (xQueueReceive(s_lines, line, portMAX_DELAY) == pdTRUE) {
            s_on_line(line);
        }
    }
}

void transfer_ble_init(transfer_ble_line_t on_line, transfer_ble_code_t on_code)
{
    s_on_line = on_line;
    s_on_code = on_code;
    s_lines = xQueueCreate(LINES_WAITING, LINE_MAX_CHARS);
    s_stack = xSemaphoreCreateMutex();
    if (s_lines == NULL || s_stack == NULL ||
        xTaskCreate(command_task, "ble_cmd", COMMAND_TASK_STACK_BYTES, NULL, tskIDLE_PRIORITY + 2, NULL) != pdPASS) {
        ESP_ERROR_CHECK(ESP_ERR_NO_MEM);
    }
}

esp_err_t transfer_ble_on(uint32_t minutes)
{
    ESP_RETURN_ON_FALSE(s_on_line != NULL && s_on_code != NULL, ESP_ERR_INVALID_STATE, TAG,
                        "transfer_ble_init() comes first");
    s_off_at_us = esp_timer_get_time() + (int64_t)minutes * 60 * 1000000;
    if (s_on) {
        return ESP_OK; /* already on: only the time is extended */
    }
    ESP_RETURN_ON_ERROR(nimble_port_init(), TAG, "Bluetooth");
    ble_hs_cfg.sync_cb = on_sync;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    /* "OpenCollar" and the last four digits of the station EUI. */
    char name[20];
    const char *eui = capture_station_eui();
    snprintf(name, sizeof(name), "OpenCollar %s", eui + strlen(eui) - 4);
    ESP_RETURN_ON_FALSE(ble_gatts_count_cfg(SERVICES) == 0 && ble_gatts_add_svcs(SERVICES) == 0 &&
                            ble_svc_gap_device_name_set(name) == 0,
                        ESP_FAIL, TAG, "service");
    /* A code for as long as Bluetooth is on now, shown until a host has given it. */
    ble_code_begin(&s_gate, esp_random());
    s_unlocked = false;
    s_close_request = false;
    s_on_code(true, s_gate.code);
    s_on = true;
    nimble_port_freertos_init(host_task);
    ESP_LOGI(TAG, "Bluetooth on for %lu minutes, as \"%s\"", (unsigned long)minutes, name);
    return ESP_OK;
}

void transfer_ble_off(void)
{
    if (!s_on) {
        return;
    }
    /* Not while a reply is being handed to the stack. */
    xSemaphoreTake(s_stack, portMAX_DELAY);
    s_on = false;
    s_synced = false;
    s_unlocked = false;
    s_on_code(false, 0);
    if (nimble_port_stop() == 0) {
        nimble_port_deinit();
    }
    s_connection = BLE_HS_CONN_HANDLE_NONE;
    xSemaphoreGive(s_stack);
    ESP_LOGI(TAG, "Bluetooth off");
}

bool transfer_ble_is_on(void)
{
    return s_on;
}

bool transfer_ble_unlocked(void)
{
    return s_unlocked;
}

bool transfer_ble_try_code(const char *digits)
{
    switch (ble_code_try(&s_gate, digits)) {
    case BLE_CODE_RIGHT:
        s_unlocked = true;
        s_on_code(false, 0);
        ESP_LOGI(TAG, "a host gave the code");
        return true;
    case BLE_CODE_CLOSED:
        /* Not here: the reply to this line must still go out. */
        ESP_LOGW(TAG, "%d wrong codes: Bluetooth goes off", BLE_CODE_TRIES);
        s_close_request = true;
        return false;
    default:
        ESP_LOGW(TAG, "a host gave a wrong code");
        return false;
    }
}

void transfer_ble_write_line(const char *line)
{
    size_t left = strlen(line);
    while (left > 0) {
        size_t piece = 0;
        int result = BLE_HS_ENOMEM;
        /* The stack's buffers fill up on a long reply; wait for its task to send them. */
        for (int attempt = 0; attempt < NOTIFY_RETRIES && result != 0; attempt++) {
            xSemaphoreTake(s_stack, portMAX_DELAY);
            const uint16_t connection = s_connection;
            if (!s_on || !s_synced || connection == BLE_HS_CONN_HANDLE_NONE) {
                xSemaphoreGive(s_stack);
                return;
            }
            const uint16_t mtu = ble_att_mtu(connection);
            piece = left < (size_t)(mtu - 3) ? left : (size_t)(mtu - 3);
            struct os_mbuf *buffer = ble_hs_mbuf_from_flat(line, (uint16_t)piece);
            result = buffer == NULL ? BLE_HS_ENOMEM : ble_gatts_notify_custom(connection, s_tx_handle, buffer);
            xSemaphoreGive(s_stack);
            if (result == BLE_HS_ENOMEM || result == BLE_HS_EBUSY) {
                vTaskDelay(pdMS_TO_TICKS(20));
            } else if (result != 0) {
                return; /* the host is gone */
            }
        }
        if (result != 0) {
            return;
        }
        line += piece;
        left -= piece;
    }
}

void transfer_ble_tick(void)
{
    /* The time is over when no host is connected, or one that never gave the code. */
    const bool idle = s_connection == BLE_HS_CONN_HANDLE_NONE || !s_unlocked;
    if (s_on && (s_close_request || (esp_timer_get_time() >= s_off_at_us && idle))) {
        transfer_ble_off();
    }
}
