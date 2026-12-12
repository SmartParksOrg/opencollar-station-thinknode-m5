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
#include "nvs.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#include "ble_code.h"
#include "ble_policy.h"
#include "capture.h"

static const char *TAG = "ble";

#define LINE_MAX_CHARS  640
#define NOTIFY_RETRIES  50
#define LINES_WAITING   2
#define COMMAND_TASK_STACK_BYTES 4096
/* Visible about once a second while Bluetooth is on only because of its setting (D118). */
#define SLOW_INTERVAL_MIN_MS 1000
#define SLOW_INTERVAL_MAX_MS 1250
/* The two settings are kept in the default settings partition. */
#define NVS_NAMESPACE "ble"
#define NVS_ALWAYS    "always"
#define NVS_CODE      "code"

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
static bool s_always;             /* the setting: on from the start, and never off by itself */
static bool s_code_needed = true; /* the setting: a host must give the code on the screen */
static bool s_slow;               /* how the station shows itself now */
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
        /* A new host is locked until it gives the code on the screen, when one is asked. */
        s_unlocked = !s_code_needed;
        s_connection = event->connect.conn_handle;
        s_line_length = 0;
        xQueueReset(s_lines);
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        s_connection = BLE_HS_CONN_HANDLE_NONE;
        if (s_on && s_unlocked && s_code_needed && !s_slow) {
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
    if (s_slow) {
        parameters.itvl_min = BLE_GAP_ADV_ITVL_MS(SLOW_INTERVAL_MIN_MS);
        parameters.itvl_max = BLE_GAP_ADV_ITVL_MS(SLOW_INTERVAL_MAX_MS);
    }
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
    /* The settings from before the restart; without them Bluetooth waits for a press and asks the code. */
    nvs_handle_t nvs;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) == ESP_OK) {
        uint8_t always = 0, code = 1;
        s_always = nvs_get_u8(nvs, NVS_ALWAYS, &always) == ESP_OK && always != 0;
        s_code_needed = nvs_get_u8(nvs, NVS_CODE, &code) != ESP_OK || code != 0;
        nvs_close(nvs);
    }
    s_lines = xQueueCreate(LINES_WAITING, LINE_MAX_CHARS);
    s_stack = xSemaphoreCreateMutex();
    if (s_lines == NULL || s_stack == NULL ||
        xTaskCreate(command_task, "ble_cmd", COMMAND_TASK_STACK_BYTES, NULL, tskIDLE_PRIORITY + 2, NULL) != pdPASS) {
        ESP_ERROR_CHECK(ESP_ERR_NO_MEM);
    }
}

/* Start the stack and make the station visible, slowly or not. */
static esp_err_t start(bool slow)
{
    ESP_RETURN_ON_FALSE(s_on_line != NULL && s_on_code != NULL, ESP_ERR_INVALID_STATE, TAG,
                        "transfer_ble_init() comes first");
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
    /* Not while the station only waits to be found: the code would keep the screen for good. */
    if (s_code_needed && !slow) {
        s_on_code(true, s_gate.code);
    }
    s_slow = slow;
    s_on = true;
    nimble_port_freertos_init(host_task);
    ESP_LOGI(TAG, "Bluetooth on as \"%s\"%s%s", name, slow ? ", shown slowly" : "", s_code_needed ? "" : ", without a code");
    return ESP_OK;
}

/* Show the station at the other pace, when no host is connected. */
static void set_pace(bool slow)
{
    if (s_slow == slow) {
        return;
    }
    s_slow = slow;
    ESP_LOGI(TAG, "Bluetooth %s", slow ? "waits to be found, shown slowly" : "easy to find");
    /* The code is on the screen only in the minutes after a press. */
    if (s_code_needed && !s_unlocked) {
        s_on_code(!slow, s_gate.code);
    }
    if (s_synced && s_connection == BLE_HS_CONN_HANDLE_NONE) {
        ble_gap_adv_stop();
        advertise();
    }
}

esp_err_t transfer_ble_start(void)
{
    s_off_at_us = 0;
    return s_always && !s_on ? start(true) : ESP_OK;
}

esp_err_t transfer_ble_on(uint32_t minutes)
{
    s_off_at_us = esp_timer_get_time() + (int64_t)minutes * 60 * 1000000;
    if (s_on) {
        set_pace(false); /* already on: the time is extended, and the station is easy to find */
        return ESP_OK;
    }
    return start(false);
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

bool transfer_ble_is_open(void)
{
    return s_on && !s_slow;
}

void transfer_ble_rest(void)
{
    s_off_at_us = 0; /* the next tick switches Bluetooth off, or to showing itself slowly */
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
    if (!s_on) {
        return;
    }
    /* A host that never gave the code does not keep Bluetooth on. */
    const ble_state_t state = {
        .always = s_always,
        .window_open = esp_timer_get_time() < s_off_at_us,
        .host = s_connection != BLE_HS_CONN_HANDLE_NONE && s_unlocked,
        .closed = s_close_request,
    };
    switch (ble_policy(&state)) {
    case BLE_OFF:
        transfer_ble_off();
        break;
    case BLE_SLOW:
        set_pace(true);
        break;
    default:
        break;
    }
}

/* Keep one of the two settings. */
static esp_err_t save(const char *name, bool value)
{
    nvs_handle_t nvs;
    ESP_RETURN_ON_ERROR(nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs), TAG, "Bluetooth setting");
    esp_err_t err = nvs_set_u8(nvs, name, value ? 1 : 0);
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    return err;
}

bool transfer_ble_always(void)
{
    return s_always;
}

esp_err_t transfer_ble_set_always(bool always)
{
    ESP_RETURN_ON_ERROR(save(NVS_ALWAYS, always), TAG, "Bluetooth setting");
    s_always = always;
    /* Switched off, Bluetooth stops by itself once nobody uses it: see transfer_ble_tick(). */
    return always && !s_on ? start(true) : ESP_OK;
}

bool transfer_ble_code_needed(void)
{
    return s_code_needed;
}

esp_err_t transfer_ble_set_code_needed(bool needed)
{
    ESP_RETURN_ON_ERROR(save(NVS_CODE, needed), TAG, "Bluetooth setting");
    if (needed == s_code_needed) {
        return ESP_OK;
    }
    s_code_needed = needed;
    if (!s_on) {
        return ESP_OK;
    }
    if (!needed) {
        /* A host that waits at the gate may go on. */
        s_unlocked = s_connection != BLE_HS_CONN_HANDLE_NONE;
        s_on_code(false, 0);
    } else {
        /* A new code for the next host; the one that is connected stays. */
        ble_code_begin(&s_gate, esp_random());
        if (!s_unlocked && !s_slow) {
            s_on_code(true, s_gate.code);
        }
    }
    return ESP_OK;
}
