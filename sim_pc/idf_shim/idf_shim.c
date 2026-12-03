#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_psram.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "cJSON.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <time.h>
#endif

#ifndef SIM_NVS_PATH
#define SIM_NVS_PATH "sim_nvs.json"
#endif

/* ---- esp_timer ---- */
int64_t esp_timer_get_time(void)
{
#ifdef _WIN32
    static LARGE_INTEGER s_freq = {0};
    static LARGE_INTEGER s_t0 = {0};
    if (s_freq.QuadPart == 0) {
        QueryPerformanceFrequency(&s_freq);
        QueryPerformanceCounter(&s_t0);
    }
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (int64_t)(((now.QuadPart - s_t0.QuadPart) * 1000000LL) / s_freq.QuadPart);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000LL + (int64_t)(ts.tv_nsec / 1000LL);
#endif
}

/* ---- Heap & PSRAM ---- */
void *heap_caps_malloc(size_t size, uint32_t caps)
{
    (void)caps;
    return malloc(size);
}

void heap_caps_free(void *ptr)
{
    free(ptr);
}

size_t heap_caps_get_free_size(uint32_t caps)
{
    if (caps & MALLOC_CAP_SPIRAM) {
        return 15U * 1024U * 1024U;
    }
    return 320U * 1024U;
}

size_t heap_caps_get_minimum_free_size(uint32_t caps)
{
    if (caps & MALLOC_CAP_SPIRAM) {
        return 14U * 1024U * 1024U;
    }
    return 280U * 1024U;
}

bool esp_psram_is_initialized(void)
{
    return true;
}

size_t esp_psram_get_size(void)
{
    return 16U * 1024U * 1024U;
}

/* ---- Mock 16MB Partition Table ---- */
static const esp_partition_t s_mock_parts[] = {
    { 0x020000U, 0x400000U, "ota_0" },
    { 0x420000U, 0x400000U, "ota_1" },
    { 0x820000U, 0x400000U, "model" },
    { 0xC20000U, 0x3E0000U, "www"   },
};

const esp_partition_t *esp_partition_find_first(esp_partition_type_t type,
                                                esp_partition_subtype_t subtype,
                                                const char *label)
{
    (void)type;
    (void)subtype;
    if (label == NULL) {
        return NULL;
    }
    for (size_t i = 0; i < sizeof(s_mock_parts) / sizeof(s_mock_parts[0]); i++) {
        if (strcmp(s_mock_parts[i].label, label) == 0) {
            return &s_mock_parts[i];
        }
    }
    return NULL;
}

/* ---- FreeRTOS Queue & Mutex ---- */
typedef struct {
    uint8_t *buf;
    uint32_t cap;
    uint32_t item_size;
    uint32_t head;
    uint32_t tail;
    uint32_t count;
} sim_queue_t;

QueueHandle_t xQueueCreate(uint32_t uxQueueLength, uint32_t uxItemSize)
{
    sim_queue_t *q = (sim_queue_t *)calloc(1, sizeof(sim_queue_t));
    if (q == NULL) return NULL;
    q->buf = (uint8_t *)calloc(uxQueueLength, uxItemSize);
    if (q->buf == NULL) {
        free(q);
        return NULL;
    }
    q->cap = uxQueueLength;
    q->item_size = uxItemSize;
    return (QueueHandle_t)q;
}

BaseType_t xQueueSend(QueueHandle_t xQueue, const void *pvItemToQueue, TickType_t xTicksToWait)
{
    (void)xTicksToWait;
    sim_queue_t *q = (sim_queue_t *)xQueue;
    if (q == NULL || pvItemToQueue == NULL || q->count >= q->cap) {
        return pdFALSE;
    }
    memcpy(q->buf + (size_t)q->tail * q->item_size, pvItemToQueue, q->item_size);
    q->tail = (q->tail + 1U) % q->cap;
    q->count++;
    return pdTRUE;
}

BaseType_t xQueueReceive(QueueHandle_t xQueue, void *pvBuffer, TickType_t xTicksToWait)
{
    (void)xTicksToWait;
    sim_queue_t *q = (sim_queue_t *)xQueue;
    if (q == NULL || pvBuffer == NULL || q->count == 0) {
        return pdFALSE;
    }
    memcpy(pvBuffer, q->buf + (size_t)q->head * q->item_size, q->item_size);
    q->head = (q->head + 1U) % q->cap;
    q->count--;
    return pdTRUE;
}

SemaphoreHandle_t xSemaphoreCreateMutex(void)
{
    static int s_dummy_mtx = 1;
    return (SemaphoreHandle_t)&s_dummy_mtx;
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t xSemaphore, TickType_t xBlockTime)
{
    (void)xSemaphore;
    (void)xBlockTime;
    return pdTRUE;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t xSemaphore)
{
    (void)xSemaphore;
    return pdTRUE;
}

/* ---- JSON-backed NVS ---- */
static cJSON *s_nvs_root = NULL;

typedef struct {
    char ns[32];
    nvs_open_mode_t mode;
} sim_nvs_slot_t;

static sim_nvs_slot_t s_nvs_slots[8];

static void ensure_nvs_loaded(void)
{
    if (s_nvs_root != NULL) {
        return;
    }
    FILE *f = fopen(SIM_NVS_PATH, "rb");
    if (f != NULL) {
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (sz > 0 && sz < 1024 * 1024) {
            char *txt = (char *)malloc((size_t)sz + 1);
            if (txt != NULL) {
                size_t n = fread(txt, 1, (size_t)sz, f);
                txt[n] = '\0';
                s_nvs_root = cJSON_Parse(txt);
                free(txt);
            }
        }
        fclose(f);
    }
    if (s_nvs_root == NULL || !cJSON_IsObject(s_nvs_root)) {
        if (s_nvs_root != NULL) cJSON_Delete(s_nvs_root);
        s_nvs_root = cJSON_CreateObject();
    }
}

esp_err_t nvs_flash_init(void)
{
    ensure_nvs_loaded();
    return ESP_OK;
}

esp_err_t nvs_flash_erase(void)
{
    if (s_nvs_root != NULL) {
        cJSON_Delete(s_nvs_root);
    }
    s_nvs_root = cJSON_CreateObject();
    remove(SIM_NVS_PATH);
    return ESP_OK;
}

esp_err_t nvs_open(const char *namespace_name, nvs_open_mode_t open_mode, nvs_handle_t *out_handle)
{
    if (namespace_name == NULL || out_handle == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    ensure_nvs_loaded();
    for (uint32_t i = 0; i < 8; i++) {
        if (s_nvs_slots[i].ns[0] == '\0') {
            snprintf(s_nvs_slots[i].ns, sizeof(s_nvs_slots[i].ns), "%s", namespace_name);
            s_nvs_slots[i].mode = open_mode;
            *out_handle = i + 1U;
            return ESP_OK;
        }
    }
    return ESP_ERR_NO_MEM;
}

void nvs_close(nvs_handle_t handle)
{
    if (handle >= 1U && handle <= 8U) {
        s_nvs_slots[handle - 1U].ns[0] = '\0';
    }
}

esp_err_t nvs_commit(nvs_handle_t handle)
{
    (void)handle;
    if (s_nvs_root == NULL) return ESP_OK;
    char *txt = cJSON_Print(s_nvs_root);
    if (txt != NULL) {
        FILE *f = fopen(SIM_NVS_PATH, "wb");
        if (f != NULL) {
            fwrite(txt, 1, strlen(txt), f);
            fclose(f);
        }
        free(txt);
    }
    return ESP_OK;
}

static cJSON *get_ns_obj(nvs_handle_t handle, bool create_if_missing)
{
    if (handle < 1U || handle > 8U || s_nvs_slots[handle - 1U].ns[0] == '\0') {
        return NULL;
    }
    ensure_nvs_loaded();
    const char *ns = s_nvs_slots[handle - 1U].ns;
    cJSON *obj = cJSON_GetObjectItemCaseSensitive(s_nvs_root, ns);
    if (obj == NULL && create_if_missing) {
        obj = cJSON_AddObjectToObject(s_nvs_root, ns);
    }
    return obj;
}

esp_err_t nvs_get_u8(nvs_handle_t handle, const char *key, uint8_t *out_value)
{
    if (key == NULL || out_value == NULL) return ESP_ERR_INVALID_ARG;
    cJSON *obj = get_ns_obj(handle, false);
    if (obj == NULL) return ESP_ERR_NVS_NOT_FOUND;
    cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!cJSON_IsNumber(it)) return ESP_ERR_NVS_NOT_FOUND;
    *out_value = (uint8_t)it->valuedouble;
    return ESP_OK;
}

esp_err_t nvs_set_u8(nvs_handle_t handle, const char *key, uint8_t value)
{
    if (key == NULL) return ESP_ERR_INVALID_ARG;
    cJSON *obj = get_ns_obj(handle, true);
    if (obj == NULL) return ESP_ERR_INVALID_STATE;
    cJSON_DeleteItemFromObjectCaseSensitive(obj, key);
    cJSON_AddNumberToObject(obj, key, (double)value);
    return ESP_OK;
}

esp_err_t nvs_get_u32(nvs_handle_t handle, const char *key, uint32_t *out_value)
{
    if (key == NULL || out_value == NULL) return ESP_ERR_INVALID_ARG;
    cJSON *obj = get_ns_obj(handle, false);
    if (obj == NULL) return ESP_ERR_NVS_NOT_FOUND;
    cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!cJSON_IsNumber(it)) return ESP_ERR_NVS_NOT_FOUND;
    *out_value = (uint32_t)it->valuedouble;
    return ESP_OK;
}

esp_err_t nvs_set_u32(nvs_handle_t handle, const char *key, uint32_t value)
{
    if (key == NULL) return ESP_ERR_INVALID_ARG;
    cJSON *obj = get_ns_obj(handle, true);
    if (obj == NULL) return ESP_ERR_INVALID_STATE;
    cJSON_DeleteItemFromObjectCaseSensitive(obj, key);
    cJSON_AddNumberToObject(obj, key, (double)value);
    return ESP_OK;
}

esp_err_t nvs_get_str(nvs_handle_t handle, const char *key, char *out_value, size_t *length)
{
    if (key == NULL || length == NULL) return ESP_ERR_INVALID_ARG;
    cJSON *obj = get_ns_obj(handle, false);
    if (obj == NULL) return ESP_ERR_NVS_NOT_FOUND;
    cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (!cJSON_IsString(it) || it->valuestring == NULL) return ESP_ERR_NVS_NOT_FOUND;
    size_t need = strlen(it->valuestring) + 1U;
    if (out_value != NULL) {
        if (*length < need) {
            *length = need;
            return ESP_ERR_INVALID_SIZE;
        }
        memcpy(out_value, it->valuestring, need);
    }
    *length = need;
    return ESP_OK;
}

esp_err_t nvs_set_str(nvs_handle_t handle, const char *key, const char *value)
{
    if (key == NULL || value == NULL) return ESP_ERR_INVALID_ARG;
    cJSON *obj = get_ns_obj(handle, true);
    if (obj == NULL) return ESP_ERR_INVALID_STATE;
    cJSON_DeleteItemFromObjectCaseSensitive(obj, key);
    cJSON_AddStringToObject(obj, key, value);
    return ESP_OK;
}
