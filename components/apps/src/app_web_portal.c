#include "app_scenes.h"
#include "bsp_input.h"
#include "disp_drv.h"
#include "gfx_2d.h"
#include "lan_portal.h"
#include "pixel_font.h"
#include "sticker_core.h"

#include <stdio.h>
#include "esp_log.h"

static const char *TAG = "app_web_portal";

static void wp_on_enter(void *ctx)
{
    (void)ctx;
    ESP_LOGI(TAG, "Entering web_portal; starting Wi-Fi + HTTP");
    lan_portal_start();
}

static void wp_on_exit(void *ctx)
{
    (void)ctx;
    lan_portal_stop();
}

static void wp_on_update(void *ctx, uint32_t dt_ms)
{
    (void)ctx;
    (void)dt_ms;
    if (lan_portal_check_idle_timeout()) {
        scene_mgr_pop();
    }
}

static void wp_on_event(void *ctx, int evt_type, int evt_arg)
{
    (void)ctx;
    if (evt_type == STV_EVT_KEY_DOWN) {
        if (evt_arg == BSP_KEY_AD5_MENU) {
            lan_portal_status_t st;
            lan_portal_get_status(&st);
            if (st.state == LAN_PORTAL_STA_READY || st.state == LAN_PORTAL_SOFTAP_READY) {
                lan_portal_start_selftest();
            }
        } else if (evt_arg == BSP_KEY_AD6_BACK) {
            ESP_LOGI(TAG, "SCENE_EVENT: exiting web_portal -> offline");
            scene_mgr_pop();
        }
    }
}

static void wp_on_render(void *ctx, uint16_t *fb)
{
    (void)ctx;
    gfx_clear(fb, GFX_COLOR_DARK_BG);

    lan_portal_status_t st;
    lan_portal_get_status(&st);

    pixel_font_draw_utf8(fb, PIXEL_FONT_12, 4, 4, "家长工作台", GFX_COLOR_ORANGE);

    uint16_t badge_col = GFX_COLOR_YELLOW;
    const char *state_zh = "连接中";
    if (st.state == LAN_PORTAL_STA_READY) {
        badge_col = GFX_COLOR_GREEN;
        state_zh = "已就绪";
    } else if (st.state == LAN_PORTAL_SOFTAP_READY) {
        badge_col = GFX_COLOR_CYAN;
        state_zh = "热点模式";
    } else if (st.state == LAN_PORTAL_ERROR) {
        badge_col = GFX_COLOR_RED;
        state_zh = "失败";
    }
    gfx_fill_round_rect(fb, 78, 4, 46, 14, 3, badge_col);
    pixel_font_draw_utf8(fb, PIXEL_FONT_12, 82, 5, state_zh, GFX_COLOR_BLACK);

    gfx_fill_round_rect(fb, 4, 24, 120, 108, 6, GFX_COLOR_PANEL_BG);
    gfx_draw_rect(fb, 4, 24, 120, 108, GFX_COLOR_GRAY);

    char line[44];
    snprintf(line, sizeof(line), "WiFi:%s", st.ssid[0] ? st.ssid : "-");
    pixel_font_draw_text_clip(fb, 8, 32, 112, line, GFX_COLOR_WHITE, 1);

    snprintf(line, sizeof(line), "IP:%s", st.ip_str);
    pixel_font_draw_text_clip(fb, 8, 48, 112, line, GFX_COLOR_CYAN, 1);

    pixel_font_draw_text_clip(fb, 8, 64, 112, "http://stickertv.local", GFX_COLOR_YELLOW, 1);

    snprintf(line, sizeof(line), "HTTP REQ:%lu", (unsigned long)st.req_count);
    pixel_font_draw_text_clip(fb, 8, 84, 112, line, GFX_COLOR_GREEN, 1);

    snprintf(line, sizeof(line), "IDLE:%lus / 600s", (unsigned long)st.idle_sec);
    pixel_font_draw_text_clip(fb, 8, 100, 112, line, GFX_COLOR_GRAY, 1);

    pixel_font_draw_utf8(fb, PIXEL_FONT_12, 22, 140, "AD6:退出离线", GFX_COLOR_WHITE);
}

static const scene_t s_web_portal_scene = {
    .name = "web_portal",
    .on_enter = wp_on_enter,
    .on_exit = wp_on_exit,
    .on_update = wp_on_update,
    .on_render = wp_on_render,
    .on_event = wp_on_event,
    .ctx = NULL,
};

const scene_t *app_web_portal_get_scene(void)
{
    return &s_web_portal_scene;
}
