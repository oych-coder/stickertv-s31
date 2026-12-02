#include "audio_engine.h"
#include "bsp_audio.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

static const char *TAG = "audio_engine";

static audio_engine_mode_t s_mode = AUDIO_MODE_IDLE;
static audio_engine_mode_t s_resume_mode = AUDIO_MODE_IDLE;

static const char *mode_name(audio_engine_mode_t m)
{
    switch (m) {
    case AUDIO_MODE_IDLE:               return "IDLE";
    case AUDIO_MODE_BT_SPEAKER:         return "BT_SPEAKER";
    case AUDIO_MODE_LOCAL_STORY:        return "LOCAL_STORY";
    case AUDIO_MODE_VOICE_INTERACT:     return "VOICE_INTERACT";
    case AUDIO_MODE_SUSPENDED_FOR_WIFI: return "SUSPENDED_WIFI";
    default:                            return "UNKNOWN";
    }
}

static void audio_task(void *arg)
{
    (void)arg;
    /* Core 1 is the sole core with 128-bit PIE/SIMD vector acceleration on ESP32-S31 */
    ESP_LOGI(TAG, "audio_task running on Core %d (PIE/SIMD core, codec_ready=%d)",
             xPortGetCoreID(), bsp_audio_is_ready() ? 1 : 0);

    for (;;) {
        /* Placeholder for Gate 1 (Bluedroid A2DP + ASRC) & Gate 2 (ES8388 + ESP-SR AFE MR) */
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

esp_err_t audio_engine_start(void)
{
    BaseType_t ok = xTaskCreatePinnedToCore(
        audio_task,
        "audio_task",
        4096,
        NULL,
        10,
        NULL,
        1 /* Core 1 hard-pinned (PIE/SIMD core) */
    );
    return (ok == pdPASS) ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t audio_engine_set_mode(audio_engine_mode_t mode)
{
    if (s_mode == mode) {
        return ESP_OK;
    }
    ESP_LOGI(TAG, "Arbiter mode switch: %s -> %s (free_sram=%u B)",
             mode_name(s_mode), mode_name(mode),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    if (mode == AUDIO_MODE_IDLE || mode == AUDIO_MODE_SUSPENDED_FOR_WIFI) {
        bsp_audio_pa_enable(false);
    }
    s_mode = mode;
    return ESP_OK;
}

audio_engine_mode_t audio_engine_get_mode(void)
{
    return s_mode;
}

void audio_engine_suspend_for_wifi(void)
{
    if (s_mode == AUDIO_MODE_SUSPENDED_FOR_WIFI) {
        return;
    }
    s_resume_mode = s_mode;
    (void)audio_engine_set_mode(AUDIO_MODE_SUSPENDED_FOR_WIFI);
}

void audio_engine_resume_after_wifi(void)
{
    if (s_mode != AUDIO_MODE_SUSPENDED_FOR_WIFI) {
        return;
    }
    audio_engine_mode_t target = s_resume_mode;
    s_resume_mode = AUDIO_MODE_IDLE;
    (void)audio_engine_set_mode(target);
}
