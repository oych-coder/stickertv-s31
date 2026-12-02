#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define STV_MAX_STICKERS 16

typedef enum {
    STV_EVT_NONE = 0,
    STV_EVT_KEY_DOWN,
    STV_EVT_KEY_UP,
    STV_EVT_KEY_LONG,
    STV_EVT_JOY_DIR,
    STV_EVT_VOICE_SIM,
    STV_EVT_SD_STATE,
} stv_evt_type_t;

typedef struct {
    stv_evt_type_t type;
    int32_t arg0;
    int32_t arg1;
} stv_event_t;

typedef struct {
    char id[24];
    char name[32];
    char pinyin[48];
    char file[32];
    bool unlocked;
} stv_sticker_meta_t;

typedef struct {
    char prompt[48];
    char pinyin[64];
    char answer[24];
    char reward_sticker[24];
    bool valid;
} stv_riddle_t;

typedef struct {
    uint16_t width;
    uint16_t height;
    uint16_t frames;
    uint16_t fps;
    uint16_t colorkey;
    const uint16_t *pixels;
    bool owns_psram;
} stv_sticker_asset_t;

typedef struct {
    uint8_t max_vol;
    uint8_t night_bl;
    char wifi_ssid[33];
    char wifi_pass[65];
} stv_settings_t;

esp_err_t sticker_core_init(void);
void sticker_core_post_event(stv_evt_type_t type, int32_t arg0, int32_t arg1);
bool sticker_core_poll_event(stv_event_t *out);

esp_err_t sticker_core_load_assets(void);
uint8_t sticker_core_get_count(void);
uint8_t sticker_core_get_unlocked_count(void);
uint8_t sticker_core_get_active_index(void);
uint32_t sticker_core_get_unlock_mask(void);
uint32_t sticker_core_get_revision(void);
const stv_sticker_meta_t *sticker_core_get_meta(uint8_t idx);
const stv_riddle_t *sticker_core_get_riddle(void);

bool sticker_core_select_next(int delta);
bool sticker_core_unlock_by_id(const char *id);
bool sticker_core_unlock_next_locked(char *out_id, size_t out_len);

esp_err_t sticker_core_upsert_sticker(const char *id, const char *name,
                                      const char *pinyin, const char *file);
esp_err_t sticker_core_delete_sticker(const char *id);
esp_err_t sticker_core_reload_riddle(void);
esp_err_t sticker_core_load_settings(stv_settings_t *out);
esp_err_t sticker_core_save_settings(const stv_settings_t *cfg);

esp_err_t sticker_core_load_active_asset(stv_sticker_asset_t *out);
void sticker_core_free_asset(stv_sticker_asset_t *asset);

#ifdef __cplusplus
}
#endif
