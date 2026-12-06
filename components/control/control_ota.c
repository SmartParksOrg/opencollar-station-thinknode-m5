/*
 * Firmware update over the command protocol: "ota begin", "ota data", "ota end", "ota abort".
 * See protocol/serial.md. Not run on a device yet.
 *
 * The new firmware goes into the application slot that is not running. It is started only
 * after its size and SHA-256 are right and ESP-IDF accepts it as an image of this project.
 * If it then fails to start, the boot loader goes back to the firmware that was running.
 *
 * The image is not signed yet: whoever holds the cable can install any firmware of this
 * project. Signed images come with Secure Boot (M7, SECURITY.md).
 */

#include <stdio.h>
#include <string.h>

#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"
#include "mbedtls/sha256.h"

#include "control_ota.h"

static const char *TAG = "ota";

#define CHUNK_MAX_BYTES 384
#define RESTART_DELAY_MS 500

static struct {
    bool active;
    esp_ota_handle_t handle;
    const esp_partition_t *partition;
    uint32_t size;
    uint32_t written;
    uint8_t sha256[32];
    mbedtls_sha256_context hash;
} s_update;

static void drop(void)
{
    if (s_update.active) {
        esp_ota_abort(s_update.handle);
        mbedtls_sha256_free(&s_update.hash);
    }
    s_update.active = false;
}

static const char *begin(const char *arguments)
{
    unsigned long size;
    char digest[65];
    if (sscanf(arguments, "%lu %64s", &size, digest) != 2 || strlen(digest) != 64) {
        return "err usage ota begin <bytes> <sha256, 64 hex digits>";
    }
    drop();
    for (int i = 0; i < 32; i++) {
        unsigned byte;
        if (sscanf(digest + 2 * i, "%2x", &byte) != 1) {
            return "err usage ota begin <bytes> <sha256, 64 hex digits>";
        }
        s_update.sha256[i] = (uint8_t)byte;
    }
    s_update.partition = esp_ota_get_next_update_partition(NULL);
    if (s_update.partition == NULL || size == 0 || size > s_update.partition->size) {
        return "err size";
    }
    /* This erases the slot, which takes some seconds. */
    if (esp_ota_begin(s_update.partition, size, &s_update.handle) != ESP_OK) {
        return "err flash";
    }
    mbedtls_sha256_init(&s_update.hash);
    mbedtls_sha256_starts(&s_update.hash, 0);
    s_update.size = (uint32_t)size;
    s_update.written = 0;
    s_update.active = true;
    ESP_LOGI(TAG, "update of %lu bytes into %s", size, s_update.partition->label);
    return NULL;
}

static const char *data(const char *arguments)
{
    static uint8_t chunk[CHUNK_MAX_BYTES];
    unsigned long offset;
    int consumed = 0;
    size_t length = 0;
    if (!s_update.active) {
        return "err no_update";
    }
    if (sscanf(arguments, "%lu %n", &offset, &consumed) != 1 || consumed == 0 ||
        mbedtls_base64_decode(chunk, sizeof(chunk), &length, (const unsigned char *)arguments + consumed,
                              strlen(arguments + consumed)) != 0 ||
        length == 0) {
        return "err usage ota data <offset> <base64, at most 384 bytes>";
    }
    /* A chunk sent again after a lost reply is already in: say so, and write nothing. */
    if (offset + length == s_update.written) {
        return NULL;
    }
    if (offset != s_update.written || offset + length > s_update.size) {
        return "err offset";
    }
    if (esp_ota_write(s_update.handle, chunk, length) != ESP_OK) {
        drop();
        return "err flash";
    }
    mbedtls_sha256_update(&s_update.hash, chunk, length);
    s_update.written += (uint32_t)length;
    return NULL;
}

static const char *end(void)
{
    uint8_t digest[32];
    if (!s_update.active) {
        return "err no_update";
    }
    if (s_update.written != s_update.size) {
        return "err incomplete";
    }
    mbedtls_sha256_finish(&s_update.hash, digest);
    mbedtls_sha256_free(&s_update.hash);
    s_update.active = false;
    if (memcmp(digest, s_update.sha256, sizeof(digest)) != 0) {
        esp_ota_abort(s_update.handle);
        return "err sha256";
    }
    /* ESP-IDF checks that this is a whole, valid application image. */
    if (esp_ota_end(s_update.handle) != ESP_OK) {
        return "err image";
    }
    esp_app_desc_t description;
    if (esp_ota_get_partition_description(s_update.partition, &description) != ESP_OK ||
        strcmp(description.project_name, esp_app_get_description()->project_name) != 0) {
        return "err not_this_project";
    }
    if (esp_ota_set_boot_partition(s_update.partition) != ESP_OK) {
        return "err flash";
    }
    ESP_LOGW(TAG, "firmware %s is installed; restarting into it", description.version);
    return NULL;
}

static void restart_task(void *arg)
{
    vTaskDelay(pdMS_TO_TICKS(RESTART_DELAY_MS)); /* time for the reply to go out */
    esp_restart();
}

const char *control_ota_command(const char *arguments, char *reply, size_t reply_size)
{
    const char *error;
    if (strncmp(arguments, "begin ", 6) == 0) {
        error = begin(arguments + 6);
        snprintf(reply, reply_size, "ok written=0 chunk=%d", CHUNK_MAX_BYTES);
    } else if (strncmp(arguments, "data ", 5) == 0) {
        error = data(arguments + 5);
        snprintf(reply, reply_size, "ok written=%lu", (unsigned long)s_update.written);
    } else if (strcmp(arguments, "end") == 0) {
        error = end();
        snprintf(reply, reply_size, "ok restarting");
        if (error == NULL && xTaskCreate(restart_task, "restart", 2048, NULL, tskIDLE_PRIORITY + 1, NULL) != pdPASS) {
            esp_restart();
        }
    } else if (strcmp(arguments, "abort") == 0) {
        drop();
        error = NULL;
        snprintf(reply, reply_size, "ok");
    } else {
        error = "err usage ota begin <bytes> <sha256> | ota data <offset> <base64> | ota end | ota abort";
    }
    return error != NULL ? error : reply;
}

void control_ota_confirm_running_firmware(void)
{
    esp_ota_img_states_t state;
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (esp_ota_get_state_partition(running, &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY) {
        /* A new firmware that got this far has its board, radio and storage working. */
        ESP_LOGI(TAG, "the new firmware works; keeping it");
        esp_ota_mark_app_valid_cancel_rollback();
    }
}
