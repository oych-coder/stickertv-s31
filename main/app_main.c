#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_app_desc.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_psram.h"
#include "esp_system.h"
#include "esp_timer.h"

#include "bsp_board.h"
#include "bsp_input.h"
#include "bsp_led.h"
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
#include "dev_cli.h"

static const char *TAG = "app_main";

static QueueHandle_t s_scene_req_q = NULL;
static volatile bool s_telemetry_en = false;
static volatile uint32_t s_telemetry_period_ms = 1000;
static volatile bool s_led_override = false;
static volatile uint8_t s_led_ovr_r = 0;
static volatile uint8_t s_led_ovr_g = 0;
static volatile uint8_t s_led_ovr_b = 0;

void app_ctrl_request_scene(app_scene_req_t req)
{
    if (s_scene_req_q != NULL) {
        (void)xQueueSend(s_scene_req_q, &req, 0);
    }
}

void app_ctrl_set_telemetry(bool enable, uint32_t period_ms)
{
    s_telemetry_period_ms = (period_ms >= 200) ? period_ms : 200;
    s_telemetry_en = enable;
}

void app_ctrl_get_telemetry(bool *out_enable, uint32_t *out_period_ms)
{
    if (out_enable != NULL) {
        *out_enable = s_telemetry_en;
    }
    if (out_period_ms != NULL) {
        *out_period_ms = s_telemetry_period_ms;
    }
}

void app_ctrl_set_led_override(bool override_en, uint8_t r, uint8_t g, uint8_t b)
{
    s_led_ovr_r = r;
    s_led_ovr_g = g;
    s_led_ovr_b = b;
    s_led_override = override_en;
}

static void handle_scene_request(app_scene_req_t req)
{
    switch (req) {
    case APP_SCENE_REQ_HOME:
        scene_mgr_pop_to_root();
        break;
    case APP_SCENE_REQ_SELFTEST:
        scene_mgr_pop_to_root();
        (void)scene_mgr_push(app_selftest_get_scene());
        break;
    case APP_SCENE_REQ_WEB_PORTAL:
        scene_mgr_pop_to_root();
        (void)scene_mgr_push(app_web_portal_get_scene());
        break;
    case APP_SCENE_REQ_POP:
        (void)scene_mgr_pop();
        break;
    case APP_SCENE_REQ_WEB_SELFTEST:
        (void)lan_portal_start_selftest();
        break;
    default:
        break;
    }
}

static void update_status_rgb_led(int64_t now_us)
{
    if (!bsp_led_is_available()) {
        return;
    }
    if (s_led_override) {
        bsp_led_set_rgb(s_led_ovr_r, s_led_ovr_g, s_led_ovr_b);
        return;
    }

    uint32_t tick50 = (uint32_t)(now_us / 50000LL);
    size_t free_sram = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    lan_portal_status_t lst;
    lan_portal_get_status(&lst);
    const char *scene_name = scene_mgr_get_active_name();

    if (free_sram < 65536U || lst.state == LAN_PORTAL_ERROR) {
        /* Red fast blink: low SRAM warning or portal error */
        uint8_t v = ((tick50 / 3U) & 1U) ? 28U : 0U;
        bsp_led_set_rgb(v, 0, 0);
        return;
    }

    if (strcmp(scene_name, "web_portal") == 0) {
        if (lst.state == LAN_PORTAL_STA_READY || lst.state == LAN_PORTAL_SOFTAP_READY) {
            bsp_led_set_rgb(0, 22, 26);
        } else {
            uint8_t on = ((tick50 / 8U) & 1U);
            bsp_led_set_rgb(0, on ? 20U : 2U, on ? 24U : 4U);
        }
        return;
    }

    switch (audio_engine_get_mode()) {
    case AUDIO_MODE_BT_SPEAKER:
        bsp_led_set_rgb(0, 8, 32);
        return;
    case AUDIO_MODE_LOCAL_STORY:
        bsp_led_set_rgb(0, 26, 4);
        return;
    case AUDIO_MODE_VOICE_INTERACT:
        bsp_led_set_rgb(30, 14, 0);
        return;
    default:
        break;
    }

    if (strcmp(scene_name, "factory_selftest") == 0) {
        bsp_led_set_rgb(20, 0, 26);
        return;
    }

    /* Default IDLE / home_clock: soft blue breathing (b in 3..16) */
    uint32_t ph = tick50 % 40U;
    uint32_t tri = (ph < 20U) ? ph : (40U - ph);
    uint8_t b = (uint8_t)(3U + (tri * 13U) / 20U);
    bsp_led_set_rgb(0, 1, b);
}

static void ui_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "ui_task running on Core %d", xPortGetCoreID());

    bsp_key_id_t last_adkey = BSP_KEY_NONE;
    bool last_wake = false;
    bool wake_long_fired = false;
    int64_t wake_down_us = 0;
    bool last_boot = false;
    bool boot_long_fired = false;
    int64_t boot_down_us = 0;
    bool last_sel = false;
    bsp_joy_dir_t last_dir = BSP_JOY_CENTER;

    int64_t last_frame_us = esp_timer_get_time();
    int64_t last_log_us = last_frame_us;
    int64_t last_led_us = 0;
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

        /* CoreBoard-1 onboard BOOT button (GPIO61):
         * Short press: home_clock <-> factory_selftest
         * Long press (>= 1200ms): toggle web_portal
         */
        if (inp.boot_pressed && !last_boot) {
            boot_down_us = frame_start_us;
            boot_long_fired = false;
            ESP_LOGI(TAG, "KEY_EVENT: boot=DOWN");
        } else if (inp.boot_pressed && !boot_long_fired &&
                   (frame_start_us - boot_down_us) >= 1200000LL) {
            boot_long_fired = true;
            ESP_LOGI(TAG, "KEY_EVENT: boot=LONG");
            if (strcmp(scene_mgr_get_active_name(), "web_portal") == 0) {
                scene_mgr_pop_to_root();
            } else {
                scene_mgr_pop_to_root();
                (void)scene_mgr_push(app_web_portal_get_scene());
            }
        } else if (!inp.boot_pressed && last_boot) {
            ESP_LOGI(TAG, "KEY_EVENT: boot=UP");
            if (!boot_long_fired) {
                ESP_LOGI(TAG, "KEY_EVENT: boot=SHORT");
                if (strcmp(scene_mgr_get_active_name(), "home_clock") == 0) {
                    (void)scene_mgr_push(app_selftest_get_scene());
                } else {
                    scene_mgr_pop_to_root();
                }
            }
        }
        last_boot = inp.boot_pressed;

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

        /* Drain CLI scene control requests on ui_task */
        app_scene_req_t sreq;
        while (s_scene_req_q != NULL && xQueueReceive(s_scene_req_q, &sreq, 0) == pdTRUE) {
            handle_scene_request(sreq);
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

        if (frame_start_us - last_led_us >= 50000) {
            last_led_us = frame_start_us;
            update_status_rgb_led(frame_start_us);
        }

        if (s_telemetry_en &&
            (frame_start_us - last_log_us) >= ((int64_t)s_telemetry_period_ms * 1000LL)) {
            last_log_us = frame_start_us;
            disp_stats_t st;
            disp_drv_get_stats(&st);
            ESP_LOGI(TAG,
                     "TELEMETRY: fps=%.1f render=%luus frames=%lu sd=%d f12=%s f16=%s sram=%uB min_sram=%uB psram=%uB",
                     (double)st.fps,
                     (unsigned long)st.last_render_us,
                     (unsigned long)st.frame_count,
                     bsp_sdcard_is_mounted() ? 1 : 0,
                     pixel_font_is_from_sd(PIXEL_FONT_12) ? "SD" : "FB",
                     pixel_font_is_from_sd(PIXEL_FONT_16) ? "SD" : "FB",
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
        }

        if (xTaskDelayUntil(&last_wake_tick, pdMS_TO_TICKS(16)) == pdFALSE) {
            /* Always yield >= 1 tick so IDLE0 feeds the task watchdog when render > 16ms */
            vTaskDelay(1);
            last_wake_tick = xTaskGetTickCount();
        }
    }
}

static const char *reset_reason_str(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_POWERON:    return "POWERON";
    case ESP_RST_EXT:        return "EXT_PIN";
    case ESP_RST_SW:         return "SW_RESET";
    case ESP_RST_PANIC:      return "PANIC";
    case ESP_RST_INT_WDT:    return "INT_WDT";
    case ESP_RST_TASK_WDT:   return "TASK_WDT";
    case ESP_RST_WDT:        return "OTHER_WDT";
    case ESP_RST_DEEPSLEEP:  return "DEEPSLEEP";
    case ESP_RST_BROWNOUT:   return "BROWNOUT";
    case ESP_RST_SDIO:       return "SDIO";
    case ESP_RST_USB:        return "USB";
    case ESP_RST_JTAG:       return "JTAG";
    case ESP_RST_EFUSE:      return "EFUSE";
    case ESP_RST_PWR_GLITCH: return "PWR_GLITCH";
    case ESP_RST_CPU_LOCKUP: return "CPU_LOCKUP";
    default:                 return "UNKNOWN";
    }
}

void app_main(void)
{
    uint32_t flash_bytes = 0;
    esp_flash_get_size(NULL, &flash_bytes);
    size_t psram_bytes = esp_psram_is_initialized() ? esp_psram_get_size() : 0;
    const esp_app_desc_t *app = esp_app_get_description();
    esp_reset_reason_t rst = esp_reset_reason();

    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "StickerTV-S31 Booting | Target: %s", bsp_board_target_name());
    ESP_LOGI(TAG, "Firmware: %s (%s %s) | IDF: %s",
             app->version, app->date, app->time, app->idf_ver);
    ESP_LOGI(TAG, "ResetReason: %s (%d)", reset_reason_str(rst), (int)rst);
    ESP_LOGI(TAG, "Flash: %lu MB | PSRAM: %u MB",
             (unsigned long)(flash_bytes / (1024U * 1024U)),
             (unsigned)(psram_bytes / (1024U * 1024U)));
    ESP_LOGI(TAG, "Free Internal SRAM: %u B (min=%u B) | Free PSRAM: %u B",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    ESP_LOGI(TAG, "========================================");

    s_scene_req_q = xQueueCreate(8, sizeof(app_scene_req_t));
    ESP_ERROR_CHECK(s_scene_req_q != NULL ? ESP_OK : ESP_ERR_NO_MEM);

    ESP_ERROR_CHECK(sticker_core_init());
    ESP_ERROR_CHECK(bsp_board_init());
    ESP_ERROR_CHECK(bsp_led_init());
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

    ESP_ERROR_CHECK(dev_cli_start());
}
