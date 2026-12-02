#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_psram.h"
#include "esp_timer.h"

#include "bsp_board.h"
#include "bsp_input.h"
#include "bsp_power.h"
#include "bsp_sdcard.h"
#include "bsp_audio.h"
#include "disp_drv.h"
#include "pixel_font.h"
#include "scene_mgr.h"
#include "sticker_core.h"
#include "stv_paths.h"
#include "audio_engine.h"
#include "lan_portal.h"
#include "app_scenes.h"

static const char *TAG = "app_main";

static void ui_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "ui_task running on Core %d", xPortGetCoreID());

    bsp_key_id_t last_adkey = BSP_KEY_NONE;
    bool last_wake = false;
    bool wake_long_fired = false;
    int64_t wake_down_us = 0;
    bool last_sel = false;
    bsp_joy_dir_t last_dir = BSP_JOY_CENTER;

    int64_t last_frame_us = esp_timer_get_time();
    int64_t last_log_us = last_frame_us;
    TickType_t last_wake_tick = xTaskGetTickCount();

    for (;;) {
        int64_t frame_start_us = esp_timer_get_time();
        uint32_t dt_ms = (uint32_t)((frame_start_us - last_frame_us) / 1000);
        if (dt_ms == 0) dt_ms = 1;
        last_frame_us = frame_start_us;

        bsp_input_state_t inp = {0};
        bsp_input_sample(&inp);

        /* ADKEY edge detection */
        if (inp.adkey_id != last_adkey) {
            if (inp.adkey_id != BSP_KEY_NONE) {
                ESP_LOGI(TAG, "KEY_EVENT: adkey=%s (%d mV)",
                         bsp_key_name(inp.adkey_id), inp.adkey_mv);
                sticker_core_post_event(STV_EVT_KEY_DOWN, inp.adkey_id, inp.adkey_mv);
            } else {
                ESP_LOGI(TAG, "KEY_EVENT: adkey=NONE (%d mV)", inp.adkey_mv);
                sticker_core_post_event(STV_EVT_KEY_UP, last_adkey, inp.adkey_mv);
            }
            last_adkey = inp.adkey_id;
        }

        /* OK/WAKE short vs long-press (>= 1200ms) detection */
        if (inp.wake_pressed && !last_wake) {
            wake_down_us = frame_start_us;
            wake_long_fired = false;
            ESP_LOGI(TAG, "KEY_EVENT: wake_ok=DOWN");
        } else if (inp.wake_pressed && !wake_long_fired &&
                   (frame_start_us - wake_down_us) >= 1200000LL) {
            wake_long_fired = true;
            ESP_LOGI(TAG, "KEY_EVENT: wake_ok=LONG");
            sticker_core_post_event(STV_EVT_KEY_LONG, BSP_KEY_WAKE_OK, 0);
        } else if (!inp.wake_pressed && last_wake) {
            ESP_LOGI(TAG, "KEY_EVENT: wake_ok=UP");
            if (!wake_long_fired) {
                sticker_core_post_event(STV_EVT_KEY_DOWN, BSP_KEY_WAKE_OK, 0);
            }
        }
        last_wake = inp.wake_pressed;

        if (inp.joy_sel_pressed != last_sel) {
            last_sel = inp.joy_sel_pressed;
            ESP_LOGI(TAG, "KEY_EVENT: joy_sel=%s", inp.joy_sel_pressed ? "DOWN" : "UP");
            if (inp.joy_sel_pressed) {
                sticker_core_post_event(STV_EVT_KEY_DOWN, BSP_KEY_JOY_SEL, 0);
            }
        }
        if (inp.joy_dir != last_dir) {
            last_dir = inp.joy_dir;
            ESP_LOGI(TAG, "JOY_EVENT: dir=%s (X=%dmV, Y=%dmV)",
                     bsp_joy_dir_name(inp.joy_dir), inp.joy_x_mv, inp.joy_y_mv);
            if (inp.joy_dir != BSP_JOY_CENTER) {
                sticker_core_post_event(STV_EVT_JOY_DIR, inp.joy_dir, 0);
            }
        }

        /* Drain unified event bus into active scene */
        stv_event_t evt;
        while (sticker_core_poll_event(&evt)) {
            scene_mgr_dispatch_event((int)evt.type, (int)evt.arg0);
        }

        bsp_power_status_t pwr = {0};
        bsp_power_read(&pwr);

        uint32_t psram_mb = (uint32_t)(esp_psram_get_size() / (1024U * 1024U));
        app_scenes_set_telemetry(&inp, pwr.vbat_mv, pwr.bat_pct,
                                 bsp_sdcard_is_mounted(), psram_mb);
        app_selftest_update_telemetry(&inp, pwr.vbat_mv, pwr.bat_pct,
                                      bsp_sdcard_is_mounted(), psram_mb);

        uint16_t *fb = disp_drv_get_back_buffer();
        int64_t render_t0 = esp_timer_get_time();
        scene_mgr_tick(dt_ms, fb);
        uint32_t render_us = (uint32_t)(esp_timer_get_time() - render_t0);

        disp_drv_swap_and_flush(render_us);

        if (frame_start_us - last_log_us >= 1000000) {
            last_log_us = frame_start_us;
            disp_stats_t st;
            disp_drv_get_stats(&st);
            ESP_LOGI(TAG, "TELEMETRY: fps=%.1f render=%luus frames=%lu sd=%d f12=%s f16=%s sram=%uB psram=%uB",
                     (double)st.fps,
                     (unsigned long)st.last_render_us,
                     (unsigned long)st.frame_count,
                     bsp_sdcard_is_mounted() ? 1 : 0,
                     pixel_font_is_from_sd(PIXEL_FONT_12) ? "SD" : "FB",
                     pixel_font_is_from_sd(PIXEL_FONT_16) ? "SD" : "FB",
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
        }

        if (xTaskDelayUntil(&last_wake_tick, pdMS_TO_TICKS(16)) == pdFALSE) {
            /* Always yield >= 1 tick so IDLE0 feeds the task watchdog when render > 16ms */
            vTaskDelay(1);
            last_wake_tick = xTaskGetTickCount();
        }
    }
}

void app_main(void)
{
    uint32_t flash_bytes = 0;
    esp_flash_get_size(NULL, &flash_bytes);
    size_t psram_bytes = esp_psram_is_initialized() ? esp_psram_get_size() : 0;

    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "StickerTV-S31 Booting | Target: %s", bsp_board_target_name());
    ESP_LOGI(TAG, "Flash: %lu MB | PSRAM: %u MB",
             (unsigned long)(flash_bytes / (1024U * 1024U)),
             (unsigned)(psram_bytes / (1024U * 1024U)));
    ESP_LOGI(TAG, "Free Internal SRAM: %u B | Free PSRAM: %u B",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    ESP_LOGI(TAG, "========================================");

    ESP_ERROR_CHECK(sticker_core_init());
    ESP_ERROR_CHECK(bsp_board_init());
    ESP_ERROR_CHECK(bsp_input_init());
    ESP_ERROR_CHECK(bsp_power_init());
    (void)bsp_sdcard_mount();
    ESP_ERROR_CHECK(bsp_audio_init());
    ESP_ERROR_CHECK(lan_portal_init());

    ESP_ERROR_CHECK(pixel_font_init());
    if (bsp_sdcard_is_mounted()) {
        (void)pixel_font_load_bin(PIXEL_FONT_12, STV_PATH_FONT_12);
        (void)pixel_font_load_bin(PIXEL_FONT_16, STV_PATH_FONT_16);
    }
    ESP_ERROR_CHECK(sticker_core_load_assets());

    ESP_ERROR_CHECK(disp_drv_init());
    ESP_ERROR_CHECK(scene_mgr_init());
    ESP_ERROR_CHECK(scene_mgr_push(app_home_clock_get_scene()));

    ESP_ERROR_CHECK(audio_engine_start());

    xTaskCreatePinnedToCore(
        ui_task,
        "ui_task",
        6144,
        NULL,
        5,
        NULL,
        0 /* Core 0 hard-pinned */
    );
}
