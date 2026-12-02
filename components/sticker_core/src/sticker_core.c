#include "sticker_core.h"
#include "stv_paths.h"
#include "bsp_sdcard.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "sticker_core";

extern const uint8_t _binary_fallback_sticker_stv_start[];
extern const uint8_t _binary_fallback_sticker_stv_end[];

#define STVS_MAGIC      0x53565453U /* 'STVS' little-endian */
#define NVS_NAMESPACE   "stv_state"
#define NVS_CFG_NS      "stv_cfg"

#if defined(_MSC_VER)
#pragma pack(push, 1)
#define STV_PACKED
#else
#define STV_PACKED __attribute__((packed))
#endif

typedef struct STV_PACKED {
    uint32_t magic;
    uint16_t version;
    uint16_t width;
    uint16_t height;
    uint16_t frames;
    uint16_t fps;
    uint16_t colorkey;
} stvs_header_t;

#if defined(_MSC_VER)
#pragma pack(pop)
#endif

static QueueHandle_t s_evt_queue = NULL;
static SemaphoreHandle_t s_core_mtx = NULL;
static stv_sticker_meta_t s_stickers[STV_MAX_STICKERS];
static uint8_t s_sticker_count = 0;
static uint8_t s_active_idx = 0;
static uint32_t s_unlock_mask = 0;
static uint32_t s_revision = 1;
static stv_riddle_t s_riddle = {0};

static void verify_custom_partitions(void)
{
    const char *labels[] = {"ota_0", "ota_1", "model", "www"};
    for (size_t i = 0; i < sizeof(labels) / sizeof(labels[0]); i++) {
        const esp_partition_t *part = esp_partition_find_first(
            ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, labels[i]);
        if (part != NULL) {
            ESP_LOGI(TAG, "Partition %-6s: offset=0x%06lx size=%lu KB",
                     part->label, (unsigned long)part->address, (unsigned long)(part->size / 1024));
        } else {
            ESP_LOGW(TAG, "Partition '%s' not found!", labels[i]);
        }
    }
}

static void save_nvs_state(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "active_idx", s_active_idx);
        nvs_set_u32(h, "unlock_mask", s_unlock_mask);
        nvs_commit(h);
        nvs_close(h);
    }
}

static void load_nvs_state(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) == ESP_OK) {
        (void)nvs_get_u8(h, "active_idx", &s_active_idx);
        (void)nvs_get_u32(h, "unlock_mask", &s_unlock_mask);
        nvs_close(h);
    }
}

static char *read_text_file(const char *path, size_t max_bytes)
{
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len <= 0 || (size_t)len > max_bytes) {
        fclose(f);
        return NULL;
    }
    char *buf = malloc((size_t)len + 1);
    if (buf == NULL) {
        fclose(f);
        return NULL;
    }
    size_t n = fread(buf, 1, (size_t)len, f);
    fclose(f);
    buf[n] = '\0';
    return buf;
}

static void apply_fallback_metadata(void)
{
    s_sticker_count = 1;
    memset(s_stickers, 0, sizeof(s_stickers));
    snprintf(s_stickers[0].id, sizeof(s_stickers[0].id), "fallback_tv");
    snprintf(s_stickers[0].name, sizeof(s_stickers[0].name), "小电视兜底");
    snprintf(s_stickers[0].pinyin, sizeof(s_stickers[0].pinyin), "xiǎo diàn shì");
    s_stickers[0].file[0] = '\0';
    s_stickers[0].unlocked = true;
    s_active_idx = 0;
    s_unlock_mask |= 1U;
}

static void apply_fallback_riddle(void)
{
    memset(&s_riddle, 0, sizeof(s_riddle));
    snprintf(s_riddle.prompt, sizeof(s_riddle.prompt), "绿色的草地");
    snprintf(s_riddle.pinyin, sizeof(s_riddle.pinyin), "lǜ sè de cǎo dì");
    snprintf(s_riddle.answer, sizeof(s_riddle.answer), "lǜ");
    snprintf(s_riddle.reward_sticker, sizeof(s_riddle.reward_sticker), "fallback_tv");
    s_riddle.valid = true;
}

static bool parse_stickers_json(void)
{
    char *json_str = read_text_file(STV_PATH_STICKERS_JSON, 16384);
    if (json_str == NULL) {
        return false;
    }

    cJSON *root = cJSON_Parse(json_str);
    free(json_str);
    if (root == NULL) {
        return false;
    }

    cJSON *arr = cJSON_GetObjectItem(root, "stickers");
    if (!cJSON_IsArray(arr)) {
        cJSON_Delete(root);
        return false;
    }

    memset(s_stickers, 0, sizeof(s_stickers));
    s_sticker_count = 0;

    cJSON *item = NULL;
    cJSON_ArrayForEach(item, arr) {
        if (s_sticker_count >= STV_MAX_STICKERS) break;
        const cJSON *id = cJSON_GetObjectItem(item, "id");
        const cJSON *name = cJSON_GetObjectItem(item, "name");
        const cJSON *pinyin = cJSON_GetObjectItem(item, "pinyin");
        const cJSON *file = cJSON_GetObjectItem(item, "file");
        const cJSON *def = cJSON_GetObjectItem(item, "unlocked_default");
        if (!cJSON_IsString(id) || !cJSON_IsString(name) || !cJSON_IsString(file)) {
            continue;
        }
        uint8_t idx = s_sticker_count;
        snprintf(s_stickers[idx].id, sizeof(s_stickers[idx].id), "%s", id->valuestring);
        snprintf(s_stickers[idx].name, sizeof(s_stickers[idx].name), "%s", name->valuestring);
        snprintf(s_stickers[idx].pinyin, sizeof(s_stickers[idx].pinyin), "%s",
                 cJSON_IsString(pinyin) ? pinyin->valuestring : "");
        snprintf(s_stickers[idx].file, sizeof(s_stickers[idx].file), "%s", file->valuestring);

        bool unlocked = (cJSON_IsTrue(def)) || ((s_unlock_mask & (1U << idx)) != 0);
        s_stickers[idx].unlocked = unlocked;
        if (unlocked) {
            s_unlock_mask |= (1U << idx);
        }
        s_sticker_count++;
    }

    cJSON_Delete(root);
    return (s_sticker_count > 0);
}

static bool parse_riddle_json(void)
{
    char *json_str = read_text_file(STV_PATH_RIDDLE_JSON, 8192);
    if (json_str == NULL) {
        return false;
    }

    cJSON *root = cJSON_Parse(json_str);
    free(json_str);
    if (root == NULL) {
        return false;
    }

    const cJSON *dr = cJSON_GetObjectItem(root, "daily_riddle");
    if (!cJSON_IsObject(dr)) {
        cJSON_Delete(root);
        return false;
    }

    const cJSON *prompt = cJSON_GetObjectItem(dr, "prompt");
    const cJSON *pinyin = cJSON_GetObjectItem(dr, "pinyin");
    const cJSON *answer = cJSON_GetObjectItem(dr, "answer");
    const cJSON *reward = cJSON_GetObjectItem(dr, "reward_sticker");
    if (!cJSON_IsString(prompt) || !cJSON_IsString(pinyin)) {
        cJSON_Delete(root);
        return false;
    }

    memset(&s_riddle, 0, sizeof(s_riddle));
    snprintf(s_riddle.prompt, sizeof(s_riddle.prompt), "%s", prompt->valuestring);
    snprintf(s_riddle.pinyin, sizeof(s_riddle.pinyin), "%s", pinyin->valuestring);
    snprintf(s_riddle.answer, sizeof(s_riddle.answer), "%s",
             cJSON_IsString(answer) ? answer->valuestring : "");
    snprintf(s_riddle.reward_sticker, sizeof(s_riddle.reward_sticker), "%s",
             cJSON_IsString(reward) ? reward->valuestring : "");
    s_riddle.valid = true;

    cJSON_Delete(root);
    return true;
}

esp_err_t sticker_core_init(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    verify_custom_partitions();

    s_evt_queue = xQueueCreate(32, sizeof(stv_event_t));
    s_core_mtx = xSemaphoreCreateMutex();
    if (s_evt_queue == NULL || s_core_mtx == NULL) {
        return ESP_ERR_NO_MEM;
    }

    load_nvs_state();
    ESP_LOGI(TAG, "sticker_core initialized (NVS active=%u mask=0x%04lx)",
             s_active_idx, (unsigned long)s_unlock_mask);
    return ESP_OK;
}

esp_err_t sticker_core_load_assets(void)
{
    bool ok_stickers = bsp_sdcard_is_mounted() && parse_stickers_json();
    if (!ok_stickers) {
        ESP_LOGW(TAG, "Using embedded Flash fallback sticker metadata");
        apply_fallback_metadata();
    } else {
        if (s_active_idx >= s_sticker_count || !s_stickers[s_active_idx].unlocked) {
            s_active_idx = 0;
            for (uint8_t i = 0; i < s_sticker_count; i++) {
                if (s_stickers[i].unlocked) {
                    s_active_idx = i;
                    break;
                }
            }
        }
        save_nvs_state();
        ESP_LOGI(TAG, "Loaded %u stickers (%u unlocked) from %s",
                 s_sticker_count, sticker_core_get_unlocked_count(), STV_PATH_STICKERS_JSON);
    }

    bool ok_riddle = bsp_sdcard_is_mounted() && parse_riddle_json();
    if (!ok_riddle) {
        ESP_LOGW(TAG, "Using fallback daily riddle");
        apply_fallback_riddle();
    } else {
        ESP_LOGI(TAG, "Loaded daily riddle: '%s' (%s)", s_riddle.prompt, s_riddle.pinyin);
    }
    return ESP_OK;
}

void sticker_core_post_event(stv_evt_type_t type, int32_t arg0, int32_t arg1)
{
    if (s_evt_queue == NULL) return;
    stv_event_t evt = { .type = type, .arg0 = arg0, .arg1 = arg1 };
    xQueueSend(s_evt_queue, &evt, 0);
}

bool sticker_core_poll_event(stv_event_t *out)
{
    if (s_evt_queue == NULL || out == NULL) return false;
    return (xQueueReceive(s_evt_queue, out, 0) == pdTRUE);
}

uint8_t sticker_core_get_count(void) { return s_sticker_count; }

uint8_t sticker_core_get_unlocked_count(void)
{
    uint8_t n = 0;
    for (uint8_t i = 0; i < s_sticker_count; i++) {
        if (s_stickers[i].unlocked) n++;
    }
    return n;
}

uint8_t sticker_core_get_active_index(void) { return s_active_idx; }
uint32_t sticker_core_get_unlock_mask(void) { return s_unlock_mask; }
uint32_t sticker_core_get_revision(void) { return s_revision; }

const stv_sticker_meta_t *sticker_core_get_meta(uint8_t idx)
{
    if (idx >= s_sticker_count) return NULL;
    return &s_stickers[idx];
}

const stv_riddle_t *sticker_core_get_riddle(void)
{
    return &s_riddle;
}

bool sticker_core_select_next(int delta)
{
    if (s_sticker_count <= 1 || delta == 0) return false;
    int step = (delta > 0) ? 1 : -1;
    uint8_t cur = s_active_idx;
    for (uint8_t i = 0; i < s_sticker_count; i++) {
        cur = (uint8_t)(((int)cur + step + s_sticker_count) % s_sticker_count);
        if (s_stickers[cur].unlocked && cur != s_active_idx) {
            s_active_idx = cur;
            save_nvs_state();
            return true;
        }
    }
    return false;
}

bool sticker_core_unlock_by_id(const char *id)
{
    if (id == NULL) return false;
    for (uint8_t i = 0; i < s_sticker_count; i++) {
        if (strcmp(s_stickers[i].id, id) == 0) {
            if (!s_stickers[i].unlocked) {
                s_stickers[i].unlocked = true;
                s_unlock_mask |= (1U << i);
                save_nvs_state();
                return true;
            }
            return false;
        }
    }
    return false;
}

bool sticker_core_unlock_next_locked(char *out_id, size_t out_len)
{
    for (uint8_t i = 0; i < s_sticker_count; i++) {
        if (!s_stickers[i].unlocked) {
            s_stickers[i].unlocked = true;
            s_unlock_mask |= (1U << i);
            s_active_idx = i;
            save_nvs_state();
            if (out_id != NULL && out_len > 0) {
                snprintf(out_id, out_len, "%s", s_stickers[i].id);
            }
            return true;
        }
    }
    return false;
}

static bool parse_stvs_blob(const uint8_t *blob, size_t size,
                            stv_sticker_asset_t *out, bool owns_psram)
{
    if (blob == NULL || size < sizeof(stvs_header_t)) return false;
    const stvs_header_t *hdr = (const stvs_header_t *)blob;
    if (hdr->magic != STVS_MAGIC || hdr->version != 1 ||
        hdr->width == 0 || hdr->height == 0 || hdr->frames == 0) {
        return false;
    }
    size_t px_bytes = (size_t)hdr->width * hdr->height * hdr->frames * sizeof(uint16_t);
    if (size < sizeof(stvs_header_t) + px_bytes) {
        return false;
    }
    out->width = hdr->width;
    out->height = hdr->height;
    out->frames = hdr->frames;
    out->fps = (hdr->fps > 0) ? hdr->fps : 4;
    out->colorkey = hdr->colorkey;
    out->pixels = (const uint16_t *)(blob + sizeof(stvs_header_t));
    out->owns_psram = owns_psram;
    return true;
}

esp_err_t sticker_core_load_active_asset(stv_sticker_asset_t *out)
{
    if (out == NULL) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));

    const stv_sticker_meta_t *meta = sticker_core_get_meta(s_active_idx);
    if (bsp_sdcard_is_mounted() && meta != NULL && meta->file[0] != '\0') {
        char path[96];
        snprintf(path, sizeof(path), "%s/%s", STV_PATH_STICKERS_DIR, meta->file);
        FILE *f = fopen(path, "rb");
        if (f != NULL) {
            fseek(f, 0, SEEK_END);
            long fsize = ftell(f);
            fseek(f, 0, SEEK_SET);
            if (fsize > (long)sizeof(stvs_header_t) && fsize < 256 * 1024) {
                uint8_t *buf = heap_caps_malloc((size_t)fsize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
                if (buf != NULL) {
                    size_t n = fread(buf, 1, (size_t)fsize, f);
                    fclose(f);
                    if (n == (size_t)fsize && parse_stvs_blob(buf, (size_t)fsize, out, true)) {
                        ESP_LOGI(TAG, "Loaded '%s' (%ux%u, %u frames) into PSRAM",
                                 path, out->width, out->height, out->frames);
                        return ESP_OK;
                    }
                    heap_caps_free(buf);
                } else {
                    fclose(f);
                }
            } else {
                fclose(f);
            }
        }
        ESP_LOGW(TAG, "Failed to load SD sticker '%s'; falling back to Flash asset", path);
    }

    size_t fb_sz = (size_t)(_binary_fallback_sticker_stv_end - _binary_fallback_sticker_stv_start);
    if (!parse_stvs_blob(_binary_fallback_sticker_stv_start, fb_sz, out, false)) {
        return ESP_FAIL;
    }
    return ESP_OK;
}

void sticker_core_free_asset(stv_sticker_asset_t *asset)
{
    if (asset == NULL) return;
    if (asset->owns_psram && asset->pixels != NULL) {
        /* pixels points 16 bytes past the start of the STVS allocation */
        const uint8_t *base = ((const uint8_t *)asset->pixels) - sizeof(stvs_header_t);
        heap_caps_free((void *)base);
    }
    memset(asset, 0, sizeof(*asset));
}

static esp_err_t write_stickers_json(void)
{
    if (!bsp_sdcard_is_mounted()) {
        return ESP_ERR_INVALID_STATE;
    }
    cJSON *root = cJSON_CreateObject();
    cJSON_AddNumberToObject(root, "version", 1);
    cJSON *arr = cJSON_AddArrayToObject(root, "stickers");
    for (uint8_t i = 0; i < s_sticker_count; i++) {
        if (strcmp(s_stickers[i].id, "fallback_tv") == 0) continue;
        cJSON *obj = cJSON_CreateObject();
        cJSON_AddStringToObject(obj, "id", s_stickers[i].id);
        cJSON_AddStringToObject(obj, "name", s_stickers[i].name);
        cJSON_AddStringToObject(obj, "pinyin", s_stickers[i].pinyin);
        cJSON_AddStringToObject(obj, "file", s_stickers[i].file);
        cJSON_AddBoolToObject(obj, "unlocked_default", s_stickers[i].unlocked);
        cJSON_AddItemToArray(arr, obj);
    }
    char *printed = cJSON_Print(root);
    cJSON_Delete(root);
    if (printed == NULL) {
        return ESP_ERR_NO_MEM;
    }
    FILE *f = fopen(STV_PATH_STICKERS_JSON, "wb");
    if (f == NULL) {
        free(printed);
        return ESP_FAIL;
    }
    size_t len = strlen(printed);
    size_t written = fwrite(printed, 1, len, f);
    fclose(f);
    free(printed);
    return (written == len) ? ESP_OK : ESP_FAIL;
}

esp_err_t sticker_core_upsert_sticker(const char *id, const char *name,
                                      const char *pinyin, const char *file)
{
    if (id == NULL || name == NULL || file == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    xSemaphoreTake(s_core_mtx, portMAX_DELAY);

    int found = -1;
    for (uint8_t i = 0; i < s_sticker_count; i++) {
        if (strcmp(s_stickers[i].id, id) == 0) {
            found = i;
            break;
        }
    }
    if (found < 0) {
        if (s_sticker_count >= STV_MAX_STICKERS) {
            xSemaphoreGive(s_core_mtx);
            return ESP_ERR_NO_MEM;
        }
        found = s_sticker_count++;
    }

    snprintf(s_stickers[found].id, sizeof(s_stickers[found].id), "%s", id);
    snprintf(s_stickers[found].name, sizeof(s_stickers[found].name), "%s", name);
    snprintf(s_stickers[found].pinyin, sizeof(s_stickers[found].pinyin), "%s", pinyin ? pinyin : "");
    snprintf(s_stickers[found].file, sizeof(s_stickers[found].file), "%s", file);
    s_stickers[found].unlocked = true;
    s_unlock_mask |= (1U << found);
    s_active_idx = (uint8_t)found;
    save_nvs_state();
    esp_err_t err = write_stickers_json();
    s_revision++;

    xSemaphoreGive(s_core_mtx);
    ESP_LOGI(TAG, "Upserted sticker '%s' (rev=%lu)", id, (unsigned long)s_revision);
    return err;
}

esp_err_t sticker_core_delete_sticker(const char *id)
{
    if (id == NULL) return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(s_core_mtx, portMAX_DELAY);

    int found = -1;
    for (uint8_t i = 0; i < s_sticker_count; i++) {
        if (strcmp(s_stickers[i].id, id) == 0) {
            found = i;
            break;
        }
    }
    if (found < 0) {
        xSemaphoreGive(s_core_mtx);
        return ESP_ERR_NOT_FOUND;
    }

    if (bsp_sdcard_is_mounted() && s_stickers[found].file[0] != '\0') {
        char path[96];
        snprintf(path, sizeof(path), "%s/%s", STV_PATH_STICKERS_DIR, s_stickers[found].file);
        remove(path);
    }

    for (uint8_t i = (uint8_t)found; i + 1 < s_sticker_count; i++) {
        s_stickers[i] = s_stickers[i + 1];
    }
    s_sticker_count--;
    if (s_sticker_count == 0) {
        apply_fallback_metadata();
    } else {
        s_unlock_mask = 0;
        for (uint8_t i = 0; i < s_sticker_count; i++) {
            if (s_stickers[i].unlocked) s_unlock_mask |= (1U << i);
        }
        if (s_active_idx >= s_sticker_count) s_active_idx = 0;
    }
    save_nvs_state();
    esp_err_t err = write_stickers_json();
    s_revision++;

    xSemaphoreGive(s_core_mtx);
    ESP_LOGI(TAG, "Deleted sticker '%s' (rev=%lu)", id, (unsigned long)s_revision);
    return err;
}

esp_err_t sticker_core_reload_riddle(void)
{
    xSemaphoreTake(s_core_mtx, portMAX_DELAY);
    bool ok = bsp_sdcard_is_mounted() && parse_riddle_json();
    if (ok) {
        s_revision++;
        ESP_LOGI(TAG, "Reloaded riddle: '%s' (%s)", s_riddle.prompt, s_riddle.pinyin);
    }
    xSemaphoreGive(s_core_mtx);
    return ok ? ESP_OK : ESP_FAIL;
}

esp_err_t sticker_core_load_settings(stv_settings_t *out)
{
    if (out == NULL) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    out->max_vol = 80;
    out->night_bl = 25;

    nvs_handle_t h;
    if (nvs_open(NVS_CFG_NS, NVS_READONLY, &h) == ESP_OK) {
        (void)nvs_get_u8(h, "max_vol", &out->max_vol);
        (void)nvs_get_u8(h, "night_bl", &out->night_bl);
        size_t l1 = sizeof(out->wifi_ssid);
        size_t l2 = sizeof(out->wifi_pass);
        (void)nvs_get_str(h, "wifi_ssid", out->wifi_ssid, &l1);
        (void)nvs_get_str(h, "wifi_pass", out->wifi_pass, &l2);
        nvs_close(h);
    }
    return ESP_OK;
}

esp_err_t sticker_core_save_settings(const stv_settings_t *cfg)
{
    if (cfg == NULL) return ESP_ERR_INVALID_ARG;
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_CFG_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    nvs_set_u8(h, "max_vol", cfg->max_vol);
    nvs_set_u8(h, "night_bl", cfg->night_bl);
    nvs_set_str(h, "wifi_ssid", cfg->wifi_ssid);
    nvs_set_str(h, "wifi_pass", cfg->wifi_pass);
    err = nvs_commit(h);
    nvs_close(h);
    return err;
}
