#include "app_scenes.h"
#include "bsp_input.h"
#include "bsp_sdcard.h"
#include "disp_drv.h"
#include "gfx_2d.h"
#include "pixel_font.h"
#include "sticker_core.h"

#include <stdio.h>
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "home_clock";

typedef struct {
    stv_sticker_asset_t asset;
    uint32_t anim_ms;
    uint32_t switch_ms;
    bool show_riddle;
    int vbat_mv;
    uint8_t bat_pct;
    bool sd_mounted;
    uint32_t last_rev;
    char toast[32];
    uint32_t toast_ms;
} home_clock_ctx_t;

static home_clock_ctx_t s_ctx = {
    .vbat_mv = 4000,
    .bat_pct = 80,
};

void app_scenes_set_telemetry(const bsp_input_state_t *input,
                              int vbat_mv, uint8_t bat_pct,
                              bool sd_mounted, uint32_t psram_mb)
{
    (void)input;
    (void)psram_mb;
    s_ctx.vbat_mv = vbat_mv;
    s_ctx.bat_pct = bat_pct;
    s_ctx.sd_mounted = sd_mounted;
}

static void reload_active_sticker(void)
{
    sticker_core_free_asset(&s_ctx.asset);
    if (sticker_core_load_active_asset(&s_ctx.asset) == ESP_OK) {
        s_ctx.switch_ms = 0;
        const stv_sticker_meta_t *m = sticker_core_get_meta(sticker_core_get_active_index());
        ESP_LOGI(TAG, "CLOCK_EVENT: sticker=%s (%s) %ux%u %uf",
                 m ? m->id : "none",
                 s_ctx.asset.owns_psram ? "PSRAM" : "FLASH",
                 s_ctx.asset.width, s_ctx.asset.height, s_ctx.asset.frames);
    }
}

static void hc_on_enter(void *ctx)
{
    (void)ctx;
    s_ctx.anim_ms = 0;
    s_ctx.switch_ms = 0;
    s_ctx.show_riddle = false;
    s_ctx.toast_ms = 0;
    s_ctx.last_rev = sticker_core_get_revision();
    reload_active_sticker();
}

static void hc_on_exit(void *ctx)
{
    (void)ctx;
    sticker_core_free_asset(&s_ctx.asset);
}

static void hc_on_update(void *ctx, uint32_t dt_ms)
{
    (void)ctx;
    s_ctx.anim_ms += dt_ms;
    if (s_ctx.switch_ms < 400) {
        s_ctx.switch_ms += dt_ms;
    }
    if (s_ctx.toast_ms > dt_ms) {
        s_ctx.toast_ms -= dt_ms;
    } else {
        s_ctx.toast_ms = 0;
    }
    uint32_t cur_rev = sticker_core_get_revision();
    if (cur_rev != s_ctx.last_rev) {
        s_ctx.last_rev = cur_rev;
        reload_active_sticker();
    }
}

static void hc_on_event(void *ctx, int evt_type, int evt_arg)
{
    (void)ctx;
    if (evt_type == STV_EVT_KEY_DOWN) {
        switch ((bsp_key_id_t)evt_arg) {
        case BSP_KEY_AD1_UP:
            ESP_LOGI(TAG, "SCENE_EVENT: pushing web_portal");
            scene_mgr_push(app_web_portal_get_scene());
            break;
        case BSP_KEY_AD3_LEFT:
            if (sticker_core_select_next(-1)) {
                s_ctx.show_riddle = false;
                reload_active_sticker();
            }
            break;
        case BSP_KEY_AD4_RIGHT:
            if (sticker_core_select_next(1)) {
                s_ctx.show_riddle = false;
                reload_active_sticker();
            }
            break;
        case BSP_KEY_AD5_MENU: {
            char uid[24] = {0};
            if (sticker_core_unlock_next_locked(uid, sizeof(uid))) {
                ESP_LOGI(TAG, "UNLOCK_EVENT: unlocked=%s mask=0x%04lx",
                         uid, (unsigned long)sticker_core_get_unlock_mask());
                snprintf(s_ctx.toast, sizeof(s_ctx.toast), "已解锁:%s", uid);
                s_ctx.toast_ms = 1800;
                s_ctx.show_riddle = false;
                reload_active_sticker();
            } else {
                snprintf(s_ctx.toast, sizeof(s_ctx.toast), "已解锁全部");
                s_ctx.toast_ms = 1200;
            }
            break;
        }
        case BSP_KEY_WAKE_OK:
        case BSP_KEY_JOY_SEL:
            s_ctx.show_riddle = !s_ctx.show_riddle;
            ESP_LOGI(TAG, "CLOCK_EVENT: bottom_mode=%s",
                     s_ctx.show_riddle ? "RIDDLE" : "STICKER");
            break;
        default:
            break;
        }
    } else if (evt_type == STV_EVT_JOY_DIR) {
        if (evt_arg == BSP_JOY_LEFT && sticker_core_select_next(-1)) {
            s_ctx.show_riddle = false;
            reload_active_sticker();
        } else if (evt_arg == BSP_JOY_RIGHT && sticker_core_select_next(1)) {
            s_ctx.show_riddle = false;
            reload_active_sticker();
        }
    } else if (evt_type == STV_EVT_KEY_LONG && evt_arg == BSP_KEY_WAKE_OK) {
        ESP_LOGI(TAG, "SCENE_EVENT: pushing factory_selftest");
        scene_mgr_push(app_selftest_get_scene());
    }
}

static void draw_battery_icon(uint16_t *fb, int x, int y, uint8_t pct)
{
    gfx_draw_rect(fb, x, y, 18, 9, GFX_COLOR_WHITE);
    gfx_fill_rect(fb, x + 18, y + 2, 2, 5, GFX_COLOR_WHITE);
    int fill_w = (pct * 14) / 100;
    if (fill_w < 1 && pct > 0) fill_w = 1;
    uint16_t col = (pct > 30) ? GFX_COLOR_GREEN : GFX_COLOR_RED;
    gfx_fill_rect(fb, x + 2, y + 2, fill_w, 5, col);
}

static void hc_on_render(void *ctx, uint16_t *fb)
{
    (void)ctx;
    gfx_clear(fb, GFX_COLOR_DARK_BG);

    /* 1. Top status bar */
    pixel_font_draw_utf8(fb, PIXEL_FONT_12, 4, 2, "贴纸电视", GFX_COLOR_ORANGE);
    const char *src_tag = (s_ctx.sd_mounted && pixel_font_is_from_sd(PIXEL_FONT_12)) ? "SD" : "FB";
    uint16_t src_col = (src_tag[0] == 'S') ? GFX_COLOR_CYAN : GFX_COLOR_YELLOW;
    pixel_font_draw_text(fb, 68, 4, src_tag, src_col, 1);
    draw_battery_icon(fb, 102, 3, s_ctx.bat_pct);

    /* 2. Live digital clock (base 08:30:00 + uptime seconds) */
    uint32_t sec_total = (uint32_t)(esp_timer_get_time() / 1000000ULL) + (8U * 3600U + 30U * 60U);
    uint32_t hh = (sec_total / 3600U) % 24U;
    uint32_t mm = (sec_total / 60U) % 60U;
    uint32_t ss = sec_total % 60U;
    char clk[16];
    snprintf(clk, sizeof(clk), "%02lu%c%02lu:%02lu",
             (unsigned long)hh, ((ss & 1U) == 0) ? ':' : ' ',
             (unsigned long)mm, (unsigned long)ss);
    pixel_font_draw_text(fb, 16, 19, clk, GFX_COLOR_WHITE, 2);

    /* 3. Center animated sticker stage (48x48 or 32x32 fallback) */
    gfx_fill_round_rect(fb, 8, 37, 112, 59, 6, GFX_COLOR_PANEL_BG);
    gfx_draw_rect(fb, 8, 37, 112, 59, 0x4228);

    if (s_ctx.asset.pixels != NULL && s_ctx.asset.frames > 0) {
        uint32_t frame_ms = 1000U / (s_ctx.asset.fps > 0 ? s_ctx.asset.fps : 4U);
        uint32_t fidx = (s_ctx.anim_ms / frame_ms) % s_ctx.asset.frames;
        const uint16_t *frame_ptr = s_ctx.asset.pixels + fidx * s_ctx.asset.width * s_ctx.asset.height;

        float t = (float)s_ctx.switch_ms / 360.0f;
        if (t > 1.0f) t = 1.0f;
        int pop_y = (int)((1.0f - tween_ease_out_back(t)) * 12.0f);

        int dx = 64 - (int)s_ctx.asset.width / 2;
        int dy = 66 - (int)s_ctx.asset.height / 2 + pop_y;
        gfx_blit_colorkey(fb, dx, dy, frame_ptr, s_ctx.asset.width, s_ctx.asset.height);
    }

    if (sticker_core_get_unlocked_count() > 1) {
        pixel_font_draw_text(fb, 13, 62, "<", GFX_COLOR_GRAY, 1);
        pixel_font_draw_text(fb, 110, 62, ">", GFX_COLOR_GRAY, 1);
    }

    /* 4. Bottom card: 16px Chinese/Pinyin + 12px subtitle */
    gfx_fill_round_rect(fb, 4, 100, 120, 56, 5, GFX_COLOR_PANEL_BG);
    gfx_draw_rect(fb, 4, 100, 120, 56, GFX_COLOR_GRAY);

    const stv_sticker_meta_t *meta = sticker_core_get_meta(sticker_core_get_active_index());
    const stv_riddle_t *riddle = sticker_core_get_riddle();

    if (s_ctx.toast_ms > 0) {
        pixel_font_draw_utf8_marquee(fb, PIXEL_FONT_16, 8, 105, 112,
                                     s_ctx.toast, GFX_COLOR_YELLOW, s_ctx.anim_ms);
        pixel_font_draw_utf8_marquee(fb, PIXEL_FONT_12, 8, 126, 112,
                                     "已保存", GFX_COLOR_GREEN, s_ctx.anim_ms);
    } else if (s_ctx.show_riddle && riddle != NULL && riddle->valid) {
        pixel_font_draw_utf8_marquee(fb, PIXEL_FONT_16, 8, 104, 112,
                                     riddle->pinyin, GFX_COLOR_CYAN, s_ctx.anim_ms);
        pixel_font_draw_utf8_marquee(fb, PIXEL_FONT_12, 8, 124, 112,
                                     riddle->prompt, GFX_COLOR_WHITE, s_ctx.anim_ms);
        pixel_font_draw_utf8(fb, PIXEL_FONT_12, 10, 140, "今日暗号 OK返回", GFX_COLOR_GRAY);
    } else if (meta != NULL) {
        pixel_font_draw_utf8_marquee(fb, PIXEL_FONT_16, 8, 104, 112,
                                     meta->name, GFX_COLOR_WHITE, s_ctx.anim_ms);
        pixel_font_draw_utf8_marquee(fb, PIXEL_FONT_12, 8, 124, 112,
                                     meta->pinyin, GFX_COLOR_YELLOW, s_ctx.anim_ms);

        /* Unlocked page dots + hint */
        uint8_t total = sticker_core_get_count();
        uint8_t active = sticker_core_get_active_index();
        int dot_x = 8;
        for (uint8_t i = 0; i < total && i < 6; i++) {
            const stv_sticker_meta_t *m = sticker_core_get_meta(i);
            uint16_t dc = (i == active) ? GFX_COLOR_ORANGE :
                          (m && m->unlocked ? GFX_COLOR_WHITE : GFX_COLOR_GRAY);
            gfx_fill_rect(fb, dot_x, 145, 4, 4, dc);
            dot_x += 7;
        }
        pixel_font_draw_utf8(fb, PIXEL_FONT_12, 46, 140, "AD1网 长按自检", GFX_COLOR_GRAY);
    }
}

static const scene_t s_home_clock_scene = {
    .name = "home_clock",
    .on_enter = hc_on_enter,
    .on_exit = hc_on_exit,
    .on_update = hc_on_update,
    .on_render = hc_on_render,
    .on_event = hc_on_event,
    .ctx = &s_ctx,
};

const scene_t *app_home_clock_get_scene(void)
{
    return &s_home_clock_scene;
}
