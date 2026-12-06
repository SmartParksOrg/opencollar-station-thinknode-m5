/*
 * Bluetooth LE transport for the station's commands, see transfer_ble.h.
 * Not run on a device yet.
 *
 * The service is the "Nordic UART Service" that many tools and browsers know: the host
 * writes lines to one characteristic and gets reply lines as notifications on the other.
 * A line may come in several writes and go out in several notifications; a newline ends it.
 */

#include "transfer_ble.h"

#include <stdio.h>
#include <string.h>

#include "esp_check.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#include "capture.h"

void ble_store_config_init(void);

static const char *TAG = "ble";

#define LINE_MAX_CHARS  640
#define NOTIFY_RETRIES  50

/* 6E400001-B5A3-F393-E0A9-E50E24DCCA9E and its two characteristics. */
static const ble_uuid128_t SERVICE_UUID = BLE_UUID128_INIT(0x9E, 0xCA, 0xDC, 0x24, 0x0E, 0xE5, 0xA9, 0xE0, 0x93, 0xF3,
                                                           0xA3, 0xB5, 0x01, 0x00, 0x40, 0x6E);
static const ble_uuid128_t RX_UUID = BLE_UUID128_INIT(0x9E, 0xCA, 0xDC, 0x24, 0x0E, 0xE5, 0xA9, 0xE0, 0x93, 0xF3, 0xA3,
                                                      0xB5, 0x02, 0x00, 0x40, 0x6E);
static const ble_uuid128_t TX_UUID = BLE_UUID128_INIT(0x9E, 0xCA, 0xDC, 0x24, 0x0E, 0xE5, 0xA9, 0xE0, 0x93, 0xF3, 0xA3,
                                                      0xB5, 0x03, 0x00, 0x40, 0x6E);

static transfer_ble_line_t s_on_line;
static transfer_ble_passkey_t s_on_passkey;
static bool s_on;
static bool s_synced;
static int64_t s_off_at_us;
static uint8_t s_address_type;
static uint16_t s_connection = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_tx_handle;
static char s_line[LINE_MAX_CHARS];
static size_t s_line_length;

/* A host counts only when the link is encrypted with a key from a pairing by code. */
static bool host_is_trusted(uint16_t connection)
{
    struct ble_gap_conn_desc description;
    return connection != BLE_HS_CONN_HANDLE_NONE && ble_gap_conn_find(connection, &description) == 0 &&
           description.sec_state.encrypted && description.sec_state.authenticated;
}

/* What the host writes: bytes of a line. */
static int on_write(uint16_t connection, uint16_t attribute, struct ble_gatt_access_ctxt *context, void *arg)
{
    if (!host_is_trusted(connection)) {
        return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;
    }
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
                s_on_line(s_line);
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
                    .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_WRITE_ENC |
                             BLE_GATT_CHR_F_WRITE_AUTHEN,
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
        s_connection = event->connect.conn_handle;
        s_line_length = 0;
        /* Ask for an encrypted link at once: a new host must pair, a known one uses its key. */
        ble_gap_security_initiate(s_connection);
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        s_connection = BLE_HS_CONN_HANDLE_NONE;
        s_on_passkey(0);
        if (s_on) {
            advertise();
        }
        break;
    case BLE_GAP_EVENT_PASSKEY_ACTION:
        if (event->passkey.params.action == BLE_SM_IOACT_DISP) {
            /* The station has a screen and no keys: it shows a code, the host types it. */
            struct ble_sm_io io = {.action = BLE_SM_IOACT_DISP, .passkey = esp_random() % 1000000};
            s_on_passkey(io.passkey);
            ble_sm_inject_io(event->passkey.conn_handle, &io);
        }
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        s_on_passkey(0);
        if (event->enc_change.status != 0 || !host_is_trusted(event->enc_change.conn_handle)) {
            ESP_LOGW(TAG, "a host did not pair; dropping it");
            ble_gap_terminate(event->enc_change.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
        } else {
            ESP_LOGI(TAG, "a paired host is connected");
        }
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING: {
        /* A host that lost its key pairs again, with a new code on the screen. */
        struct ble_gap_conn_desc description;
        if (ble_gap_conn_find(event->repeat_pairing.conn_handle, &description) == 0) {
            ble_store_util_delete_peer(&description.peer_id_addr);
        }
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    }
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

void transfer_ble_init(transfer_ble_line_t on_line, transfer_ble_passkey_t on_passkey)
{
    s_on_line = on_line;
    s_on_passkey = on_passkey;
}

esp_err_t transfer_ble_on(uint32_t minutes)
{
    ESP_RETURN_ON_FALSE(s_on_line != NULL && s_on_passkey != NULL, ESP_ERR_INVALID_STATE, TAG,
                        "transfer_ble_init() comes first");
    s_off_at_us = esp_timer_get_time() + (int64_t)minutes * 60 * 1000000;
    if (s_on) {
        return ESP_OK; /* already on: only the time is extended */
    }
    ESP_RETURN_ON_ERROR(nimble_port_init(), TAG, "Bluetooth");
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    /* Pairing by a code on the station's screen, with keys that are kept. */
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_DISPLAY_ONLY;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    /* "OpenCollar" and the last four digits of the station EUI. */
    char name[20];
    const char *eui = capture_station_eui();
    snprintf(name, sizeof(name), "OpenCollar %s", eui + strlen(eui) - 4);
    ESP_RETURN_ON_FALSE(ble_gatts_count_cfg(SERVICES) == 0 && ble_gatts_add_svcs(SERVICES) == 0 &&
                            ble_svc_gap_device_name_set(name) == 0,
                        ESP_FAIL, TAG, "service");
    ble_store_config_init();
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
    s_on = false;
    s_synced = false;
    s_on_passkey(0);
    if (nimble_port_stop() == 0) {
        nimble_port_deinit();
    }
    s_connection = BLE_HS_CONN_HANDLE_NONE;
    ESP_LOGI(TAG, "Bluetooth off");
}

bool transfer_ble_is_on(void)
{
    return s_on;
}

void transfer_ble_write_line(const char *line)
{
    const uint16_t connection = s_connection;
    if (!s_on || !s_synced || !host_is_trusted(connection)) {
        return;
    }
    size_t left = strlen(line);
    while (left > 0) {
        const uint16_t mtu = ble_att_mtu(connection);
        const size_t piece = left < (size_t)(mtu - 3) ? left : (size_t)(mtu - 3);
        int result = BLE_HS_ENOMEM;
        /* The stack's buffers fill up on a long reply; wait for them to drain. */
        for (int attempt = 0; attempt < NOTIFY_RETRIES && result != 0; attempt++) {
            struct os_mbuf *buffer = ble_hs_mbuf_from_flat(line, (uint16_t)piece);
            result = buffer == NULL ? BLE_HS_ENOMEM : ble_gatts_notify_custom(connection, s_tx_handle, buffer);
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
    if (s_on && esp_timer_get_time() >= s_off_at_us && s_connection == BLE_HS_CONN_HANDLE_NONE) {
        transfer_ble_off();
    }
}
