#include "app_scenes.h"
#include "bsp_input.h"
#include "bsp_sdcard.h"
#include "disp_drv.h"
#include "gfx_2d.h"
#include "pixel_font.h"
#include "sticker_core.h"

#include <stdio.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_psram.h"

static const char *TAG = "factory_selftest";

typedef struct {
    bsp_input_state_t input;
    int vbat_mv;
    uint8_t bat_pct;
    bool sd_mounted;
    uint32_t psram_mb;
} selftest_ctx_t;

static selftest_ctx_t s_st_ctx = {0};

/* Called alongside home_clock telemetry updates */
void app_selftest_update_telemetry(const bsp_input_state_t *input,
                                   int vbat_mv, uint8_t bat_pct,
                                   bool sd_mounted, uint32_t psram_mb)
{
    if (input != NULL) s_st_ctx.input = *input;
    s_st_ctx.vbat_mv = vbat_mv;
    s_st_ctx.bat_pct = bat_pct;
    s_st_ctx.sd_mounted = sd_mounted;
    s_st_ctx.psram_mb = psram_mb;
}

static void st_on_enter(void *ctx)
{
    (void)ctx;
    ESP_LOGI(TAG, "Entered factory self-test screen");
}

static void st_on_event(void *ctx, int evt_type, int evt_arg)
{
    (void)ctx;
    if ((evt_type == STV_EVT_KEY_DOWN && evt_arg == BSP_KEY_AD6_BACK) ||
        (evt_type == STV_EVT_KEY_LONG && evt_arg == BSP_KEY_WAKE_OK)) {
        ESP_LOGI(TAG, "SCENE_EVENT: exiting factory_selftest");
        scene_mgr_pop();
    }
}

static void st_on_render(void *ctx, uint16_t *fb)
{
    (void)ctx;
    gfx_clear(fb, GFX_COLOR_DARK_BG);

    /* Top color verification bars */
    gfx_fill_rect(fb, 0,   0, 32, 6, GFX_COLOR_RED);
    gfx_fill_rect(fb, 32,  0, 32, 6, GFX_COLOR_GREEN);
    gfx_fill_rect(fb, 64,  0, 32, 6, GFX_COLOR_BLUE);
    gfx_fill_rect(fb, 96,  0, 32, 6, GFX_COLOR_YELLOW);

    pixel_font_draw_utf8(fb, PIXEL_FONT_12, 4, 9, "工程自检", GFX_COLOR_WHITE);
    pixel_font_draw_utf8(fb, PIXEL_FONT_12, 74, 9, "AD6返回", GFX_COLOR_GRAY);

    gfx_fill_round_rect(fb, 4, 24, 120, 132, 5, GFX_COLOR_PANEL_BG);
    gfx_draw_rect(fb, 4, 24, 120, 132, GFX_COLOR_GRAY);

    disp_stats_t st;
    disp_drv_get_stats(&st);

    char line[32];
    snprintf(line, sizeof(line), "FPS:%4.1f D:%luus",
             (double)st.fps, (unsigned long)st.last_render_us);
    pixel_font_draw_text_clip(fb, 8, 29, 112, line, GFX_COLOR_CYAN, 1);

    snprintf(line, sizeof(line), "RAM:%u/%uK P:%uM",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024U),
             (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024U),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / (1024U * 1024U)));
    pixel_font_draw_text_clip(fb, 8, 42, 112, line, GFX_COLOR_GREEN, 1);

    snprintf(line, sizeof(line), "SD:%s F12:%s F16:%s",
             s_st_ctx.sd_mounted ? "OK" : "NO",
             pixel_font_is_from_sd(PIXEL_FONT_12) ? "SD" : "FB",
             pixel_font_is_from_sd(PIXEL_FONT_16) ? "SD" : "FB");
    pixel_font_draw_text_clip(fb, 8, 55, 112, line, GFX_COLOR_WHITE, 1);

    bsp_key_id_t active_key = s_st_ctx.input.adkey_id;
    if (s_st_ctx.input.wake_pressed) active_key = BSP_KEY_WAKE_OK;
    else if (s_st_ctx.input.joy_sel_pressed) active_key = BSP_KEY_JOY_SEL;

    snprintf(line, sizeof(line), "KEY:%s %4dmV",
             bsp_key_name(active_key), s_st_ctx.input.adkey_mv);
    pixel_font_draw_text_clip(fb, 8, 70, 112, line,
                              (active_key == BSP_KEY_NONE) ? GFX_COLOR_WHITE : GFX_COLOR_YELLOW, 1);

    /* ADKEY voltage gauge bar (0..2000 mV S31 ADC1 0dB full scale) */
    gfx_draw_rect(fb, 8, 81, 112, 8, GFX_COLOR_GRAY);
    int bar_w = (s_st_ctx.input.adkey_mv * 110) / 2000;
    if (bar_w < 0) bar_w = 0;
    if (bar_w > 110) bar_w = 110;
    gfx_fill_rect(fb, 9, 82, bar_w, 6, GFX_COLOR_YELLOW);

    snprintf(line, sizeof(line), "JOY:%s %d/%d",
             bsp_joy_dir_name(s_st_ctx.input.joy_dir),
             s_st_ctx.input.joy_x_mv / 100, s_st_ctx.input.joy_y_mv / 100);
    pixel_font_draw_text_clip(fb, 8, 95, 112, line, GFX_COLOR_ORANGE, 1);

    snprintf(line, sizeof(line), "BAT:%d.%02dV (%u%%)",
             s_st_ctx.vbat_mv / 1000, (s_st_ctx.vbat_mv % 1000) / 10, s_st_ctx.bat_pct);
    pixel_font_draw_text_clip(fb, 8, 108, 112, line, GFX_COLOR_WHITE, 1);

    snprintf(line, sizeof(line), "NVS:i=%u m=0x%02lx",
             sticker_core_get_active_index(),
             (unsigned long)sticker_core_get_unlock_mask());
    pixel_font_draw_text_clip(fb, 8, 121, 112, line, GFX_COLOR_CYAN, 1);

    snprintf(line, sizeof(line), "STK:%u/%u",
             sticker_core_get_unlocked_count(), sticker_core_get_count());
    pixel_font_draw_text_clip(fb, 8, 134, 112, line, GFX_COLOR_GREEN, 1);
}

static const scene_t s_selftest_scene = {
    .name = "factory_selftest",
    .on_enter = st_on_enter,
    .on_exit = NULL,
    .on_update = NULL,
    .on_render = st_on_render,
    .on_event = st_on_event,
    .ctx = &s_st_ctx,
};

const scene_t *app_selftest_get_scene(void)
{
    return &s_selftest_scene;
}
