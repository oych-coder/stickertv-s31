#include "bsp_audio.h"
#include "bsp_board.h"

#include "driver/gpio.h"
#include "esp_log.h"

static const char *TAG = "bsp_audio";
static bool s_ready = false;

esp_err_t bsp_audio_init(void)
{
    bsp_audio_pa_enable(false);

#if CONFIG_STICKERTV_AUDIO_CODEC_ES8311
    ESP_LOGI(TAG, "Audio BSP configured for onboard ES8311 + NS4150B (Gate 1 BT Speaker pending bring-up)");
#else
    ESP_LOGI(TAG, "Audio BSP configured for ES8388 dual-diff AEC (Gate 2 pending bring-up)");
#endif
    s_ready = false;
    return ESP_OK;
}

bool bsp_audio_is_ready(void)
{
    return s_ready;
}

void bsp_audio_pa_enable(bool enable)
{
    gpio_set_level(BSP_PIN_PA_EN, enable ? 1 : 0);
}
