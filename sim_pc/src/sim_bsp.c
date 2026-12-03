#include "bsp_input.h"
#include "bsp_power.h"
#include "bsp_sdcard.h"
#include "bsp_audio.h"
#include "audio_engine.h"
#include "esp_log.h"

#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#define sim_mkdir(p) _mkdir(p)
#else
#include <sys/stat.h>
#define sim_mkdir(p) mkdir(p, 0755)
#endif

static const char *TAG = "sim_bsp";

static bsp_input_state_t s_input = {
    .adkey_mv = 1800,
    .adkey_id = BSP_KEY_NONE,
    .joy_x_mv = 900,
    .joy_y_mv = 900,
    .joy_dir = BSP_JOY_CENTER,
};

static int s_vbat_mv = 4080;
static uint8_t s_bat_pct = 86;
static bool s_charging = false;
static bool s_sd_mounted = false;
static audio_engine_mode_t s_audio_mode = AUDIO_MODE_IDLE;

/* ---- Simulator control hooks ---- */
void sim_bsp_set_input(bsp_key_id_t adkey, bsp_joy_dir_t joy_dir, bool wake, bool joy_sel)
{
    static const int adkey_mv_table[] = {
        1800, /* NONE */
        0,    /* AD1_UP */
        517,  /* AD2_DOWN */
        870,  /* AD3_LEFT */
        1164, /* AD4_RIGHT */
        1414, /* AD5_MENU */
        1613, /* AD6_BACK */
    };
    s_input.adkey_id = adkey;
    s_input.adkey_mv = (adkey <= BSP_KEY_AD6_BACK) ? adkey_mv_table[adkey] : 1800;
    s_input.joy_dir = joy_dir;
    s_input.joy_x_mv = (joy_dir == BSP_JOY_LEFT) ? 200 : (joy_dir == BSP_JOY_RIGHT) ? 1600 : 900;
    s_input.joy_y_mv = (joy_dir == BSP_JOY_DOWN) ? 200 : (joy_dir == BSP_JOY_UP) ? 1600 : 900;
    s_input.wake_pressed = wake;
    s_input.joy_sel_pressed = joy_sel;
    s_input.boot_pressed = false;
}

void sim_bsp_cycle_battery(void)
{
    if (s_bat_pct >= 80) {
        s_vbat_mv = 3680;
        s_bat_pct = 42;
        s_charging = false;
    } else if (s_bat_pct >= 30) {
        s_vbat_mv = 3390;
        s_bat_pct = 10;
        s_charging = true;
    } else {
        s_vbat_mv = 4150;
        s_bat_pct = 94;
        s_charging = false;
    }
    ESP_LOGI(TAG, "Simulated battery -> %dmV (%u%%, charging=%d)",
             s_vbat_mv, s_bat_pct, s_charging ? 1 : 0);
}

/* ---- BSP Input ---- */
esp_err_t bsp_input_init(void)
{
    return ESP_OK;
}

esp_err_t bsp_input_sample(bsp_input_state_t *out)
{
    if (out == NULL) return ESP_ERR_INVALID_ARG;
    *out = s_input;
    return ESP_OK;
}

const char *bsp_key_name(bsp_key_id_t key)
{
    switch (key) {
    case BSP_KEY_NONE:      return "NONE";
    case BSP_KEY_AD1_UP:    return "AD1_UP";
    case BSP_KEY_AD2_DOWN:  return "AD2_DN";
    case BSP_KEY_AD3_LEFT:  return "AD3_LT";
    case BSP_KEY_AD4_RIGHT: return "AD4_RT";
    case BSP_KEY_AD5_MENU:  return "AD5_MN";
    case BSP_KEY_AD6_BACK:  return "AD6_BK";
    case BSP_KEY_WAKE_OK:   return "OK_WAK";
    case BSP_KEY_JOY_SEL:   return "JOYSEL";
    default:                return "UNK";
    }
}

const char *bsp_joy_dir_name(bsp_joy_dir_t dir)
{
    switch (dir) {
    case BSP_JOY_CENTER: return "CTR";
    case BSP_JOY_LEFT:   return "L";
    case BSP_JOY_RIGHT:  return "R";
    case BSP_JOY_UP:     return "U";
    case BSP_JOY_DOWN:   return "D";
    default:             return "?";
    }
}

/* ---- BSP Power ---- */
esp_err_t bsp_power_init(void)
{
    return ESP_OK;
}

esp_err_t bsp_power_read(bsp_power_status_t *out)
{
    if (out == NULL) return ESP_ERR_INVALID_ARG;
    out->vbat_mv = s_vbat_mv;
    out->bat_pct = s_bat_pct;
    out->charging = s_charging;
    return ESP_OK;
}

/* ---- BSP SDCard (maps BSP_SDCARD_MOUNT_POINT to local sim_pc/sdcard directory) ---- */
esp_err_t bsp_sdcard_mount(void)
{
    sim_mkdir(BSP_SDCARD_MOUNT_POINT);
    s_sd_mounted = true;
    ESP_LOGI(TAG, "Virtual SD mounted -> %s", BSP_SDCARD_MOUNT_POINT);
    return ESP_OK;
}

void bsp_sdcard_unmount(void)
{
    s_sd_mounted = false;
    ESP_LOGI(TAG, "Virtual SD unmounted");
}

bool bsp_sdcard_is_mounted(void)
{
    return s_sd_mounted;
}

uint32_t bsp_sdcard_get_free_mb(void)
{
    return s_sd_mounted ? 14800U : 0U;
}

/* ---- BSP Audio & Audio Engine Stubs ---- */
esp_err_t bsp_audio_init(void) { return ESP_OK; }
bool bsp_audio_is_ready(void) { return true; }
void bsp_audio_pa_enable(bool enable) { (void)enable; }

esp_err_t audio_engine_start(void) { return ESP_OK; }
esp_err_t audio_engine_set_mode(audio_engine_mode_t mode) { s_audio_mode = mode; return ESP_OK; }
audio_engine_mode_t audio_engine_get_mode(void) { return s_audio_mode; }
void audio_engine_suspend_for_wifi(void) { s_audio_mode = AUDIO_MODE_SUSPENDED_FOR_WIFI; }
void audio_engine_resume_after_wifi(void) { s_audio_mode = AUDIO_MODE_IDLE; }
