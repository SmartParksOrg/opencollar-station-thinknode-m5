/*
 * The frame log on the station, see frame_log.h. Runs on unit B (docs/hardware/thinknode-m5.md).
 */

#include "frame_log.h"

#include <errno.h>
#include <stdbool.h>

#include "esp_check.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "frame_log_core.h"

static const char *TAG = "frame_log";

#define FRAMES_PARTITION   "frames"
#define CONFIG_PARTITION   "cfg"
#define NVS_NAMESPACE      "frame_log"
#define NVS_SEQUENCE_FLOOR "seq_floor"
#define NVS_FIRST_UNACKED  "first_unack"

static const esp_partition_t *s_partition;
static flog_t s_log;
static SemaphoreHandle_t s_lock;
static nvs_handle_t s_nvs;
static uint32_t s_first_unacknowledged;

static int flash_read(void *context, uint32_t offset, void *bytes, size_t length)
{
    return esp_partition_read(s_partition, offset, bytes, length) == ESP_OK ? 0 : -EIO;
}

static int flash_write(void *context, uint32_t offset, const void *bytes, size_t length)
{
    return esp_partition_write(s_partition, offset, bytes, length) == ESP_OK ? 0 : -EIO;
}

static int flash_erase(void *context, uint32_t offset)
{
    return esp_partition_erase_range(s_partition, offset, s_partition->erase_size) == ESP_OK ? 0 : -EIO;
}

/* The station's settings partition. One that cannot be read holds nothing usable. */
static esp_err_t config_init(void)
{
    esp_err_t err = nvs_flash_init_partition(CONFIG_PARTITION);
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "the %s partition holds no settings of this firmware; erasing it", CONFIG_PARTITION);
        ESP_RETURN_ON_ERROR(nvs_flash_erase_partition(CONFIG_PARTITION), TAG, "erase %s", CONFIG_PARTITION);
        err = nvs_flash_init_partition(CONFIG_PARTITION);
    }
    ESP_RETURN_ON_ERROR(err, TAG, "settings partition %s", CONFIG_PARTITION);
    return nvs_open_from_partition(CONFIG_PARTITION, NVS_NAMESPACE, NVS_READWRITE, &s_nvs);
}

esp_err_t frame_log_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    ESP_RETURN_ON_FALSE(s_lock != NULL, ESP_ERR_NO_MEM, TAG, "lock");
    s_partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_UNDEFINED,
                                           FRAMES_PARTITION);
    ESP_RETURN_ON_FALSE(s_partition != NULL, ESP_ERR_NOT_FOUND, TAG, "no partition named %s", FRAMES_PARTITION);

    ESP_RETURN_ON_ERROR(config_init(), TAG, "settings");
    uint32_t floor = 0;
    const esp_err_t err = nvs_get_u32(s_nvs, NVS_SEQUENCE_FLOOR, &floor);
    ESP_RETURN_ON_FALSE(err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND, err, TAG, "sequence floor");

    const esp_err_t ack_err = nvs_get_u32(s_nvs, NVS_FIRST_UNACKED, &s_first_unacknowledged);
    ESP_RETURN_ON_FALSE(ack_err == ESP_OK || ack_err == ESP_ERR_NVS_NOT_FOUND, ack_err, TAG, "acknowledge mark");

    const flog_flash_t flash = {
        .read = flash_read,
        .write = flash_write,
        .erase_sector = flash_erase,
        .size_bytes = s_partition->size,
        .sector_bytes = s_partition->erase_size,
    };
    ESP_RETURN_ON_FALSE(flog_open(&s_log, &flash, floor) == 0, ESP_FAIL, TAG, "open");
    if (s_log.records == 0 && s_log.write_offset != 0) {
        /* Bytes of another firmware and not one record of ours: nothing to lose. */
        ESP_LOGW(TAG, "the %s partition holds no records of this firmware; erasing it", FRAMES_PARTITION);
        ESP_RETURN_ON_FALSE(flog_clear(&s_log) == 0, ESP_FAIL, TAG, "erase");
    }
    ESP_LOGI(TAG, "%lu records, next sequence %lu, %s", (unsigned long)s_log.records,
             (unsigned long)s_log.next_sequence, flog_free_bytes(&s_log) == 0 ? "FULL" : "room left");
    return ESP_OK;
}

uint32_t frame_log_next_sequence(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const uint32_t sequence = s_log.next_sequence;
    xSemaphoreGive(s_lock);
    return sequence;
}

esp_err_t frame_log_store(const char *record, size_t length)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const int err = flog_append(&s_log, record, length);
    xSemaphoreGive(s_lock);
    switch (err) {
    case 0:
        return ESP_OK;
    case -ENOSPC:
        return ESP_ERR_NO_MEM;
    case -EMSGSIZE:
        return ESP_ERR_INVALID_SIZE;
    default:
        ESP_LOGE(TAG, "the flash did not keep a record");
        return ESP_FAIL;
    }
}

void frame_log_info(frame_log_info_t *info)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    info->records = s_log.records;
    info->next_sequence = s_log.next_sequence;
    info->free_bytes = flog_free_bytes(&s_log);
    info->first_unacknowledged = s_first_unacknowledged;
    xSemaphoreGive(s_lock);
}

esp_err_t frame_log_read_all(frame_log_visit_t visit, void *arg)
{
    return frame_log_read_from(0, visit, arg);
}

esp_err_t frame_log_read_from(uint32_t from, frame_log_visit_t visit, void *arg)
{
    static char record[FRAME_LOG_RECORD_MAX_BYTES + 1];
    flog_cursor_t cursor;
    flog_rewind(&cursor);
    for (;;) {
        size_t length = 0;
        uint32_t sequence = 0;
        /* The lock is held per record, so storing is never kept waiting by a slow reader. */
        xSemaphoreTake(s_lock, portMAX_DELAY);
        const int err = flog_next(&s_log, &cursor, record, FRAME_LOG_RECORD_MAX_BYTES, &length, &sequence);
        xSemaphoreGive(s_lock);
        if (err == -ENOENT) {
            return ESP_OK;
        }
        ESP_RETURN_ON_FALSE(err == 0, ESP_FAIL, TAG, "read");
        if (sequence < from) {
            continue;
        }
        record[length] = '\0';
        if (!visit(record, length, sequence, arg)) {
            return ESP_OK;
        }
    }
}

esp_err_t frame_log_clear(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    /* The floor first: if the power goes during the erase, no sequence number comes twice. */
    esp_err_t err = nvs_set_u32(s_nvs, NVS_SEQUENCE_FLOOR, s_log.next_sequence);
    if (err == ESP_OK) {
        err = nvs_commit(s_nvs);
    }
    if (err == ESP_OK && flog_clear(&s_log) != 0) {
        err = ESP_FAIL;
    }
    xSemaphoreGive(s_lock);
    return err;
}

esp_err_t frame_log_acknowledge(uint32_t through)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    esp_err_t err = ESP_OK;
    /* A host cannot confirm what was never stored. */
    const uint32_t first = through + 1u > s_log.next_sequence ? s_log.next_sequence : through + 1u;
    if (first > s_first_unacknowledged) {
        err = nvs_set_u32(s_nvs, NVS_FIRST_UNACKED, first);
        if (err == ESP_OK) {
            err = nvs_commit(s_nvs);
        }
        if (err == ESP_OK) {
            s_first_unacknowledged = first;
        }
    }
    const bool all_confirmed = err == ESP_OK && s_log.records > 0 && s_first_unacknowledged >= s_log.next_sequence;
    xSemaphoreGive(s_lock);
    if (all_confirmed) {
        ESP_LOGI(TAG, "a host has every record; erasing the log");
        err = frame_log_clear();
    }
    return err;
}
