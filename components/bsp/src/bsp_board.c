#include "bsp_board.h"

#include "driver/ledc.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_log.h"

static const char *TAG = "bsp_board";

static adc_oneshot_unit_handle_t s_adc1_handle = NULL;
static adc_cali_handle_t s_adc1_cali_handle = NULL;
static bool s_bl_enabled = false;

esp_err_t bsp_board_init(void)
{
    /* Force PA_EN low immediately to prevent startup pop noise */
    gpio_config_t pa_cfg = {
        .pin_bit_mask = (1ULL << BSP_PIN_PA_EN),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&pa_cfg));
    gpio_set_level(BSP_PIN_PA_EN, 0);

    if (BSP_PIN_LCD_BL != GPIO_NUM_NC && BSP_PIN_LCD_BL != BSP_PIN_PA_EN) {
        ledc_timer_config_t bl_timer = {
            .speed_mode = LEDC_LOW_SPEED_MODE,
            .duty_resolution = LEDC_TIMER_10_BIT,
            .timer_num = LEDC_TIMER_0,
            .freq_hz = 20000,
            .clk_cfg = LEDC_AUTO_CLK,
        };
        ESP_ERROR_CHECK(ledc_timer_config(&bl_timer));

        ledc_channel_config_t bl_chan = {
            .gpio_num = BSP_PIN_LCD_BL,
            .speed_mode = LEDC_LOW_SPEED_MODE,
            .channel = LEDC_CHANNEL_0,
            .intr_type = LEDC_INTR_DISABLE,
            .timer_sel = LEDC_TIMER_0,
            .duty = 1023,
            .hpoint = 0,
        };
        ESP_ERROR_CHECK(ledc_channel_config(&bl_chan));
        s_bl_enabled = true;
    }

    ESP_LOGI(TAG, "Board initialized (target=%s, PA_EN=GPIO%d LOW)",
             bsp_board_target_name(), (int)BSP_PIN_PA_EN);
    return ESP_OK;
}

const char *bsp_board_target_name(void)
{
#if CONFIG_STICKERTV_TARGET_S31_MINITOO_V1
    return "S31_MINITOO_V1";
#elif CONFIG_STICKERTV_TARGET_S31_COREBOARD
    return "S31_COREBOARD";
#else
    return "S31_UNKNOWN";
#endif
}

void bsp_board_set_backlight(uint8_t percent)
{
    if (!s_bl_enabled) {
        return;
    }
    if (percent > 100) {
        percent = 100;
    }
    uint32_t duty = (1023U * percent) / 100U;
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

esp_err_t bsp_adc1_init(void)
{
    if (s_adc1_handle != NULL) {
        return ESP_OK;
    }

    adc_oneshot_unit_init_cfg_t unit_cfg = {
        .unit_id = BSP_ADC_UNIT,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&unit_cfg, &s_adc1_handle));

    /* ESP32-S31 only supports ADC_ATTEN_DB_0 (0~2000 mV single-ended) with Line Fitting */
    adc_cali_line_fitting_config_t cali_cfg = {
        .unit_id = BSP_ADC_UNIT,
        .atten = ADC_ATTEN_DB_0,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    esp_err_t ret = adc_cali_create_scheme_line_fitting(&cali_cfg, &s_adc1_cali_handle);
    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "ADC1 S31 line fitting calibration enabled (0dB, <=2000mV)");
    } else {
        ESP_LOGW(TAG, "ADC1 calibration init failed (%s)", esp_err_to_name(ret));
        s_adc1_cali_handle = NULL;
    }
    return ESP_OK;
}

adc_oneshot_unit_handle_t bsp_adc1_get_handle(void)
{
    return s_adc1_handle;
}

esp_err_t bsp_adc1_read_mv(adc_channel_t channel, int *out_mv)
{
    if (out_mv == NULL || s_adc1_handle == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    int raw = 0;
    esp_err_t err = adc_oneshot_read(s_adc1_handle, channel, &raw);
    if (err != ESP_OK) {
        return err;
    }
    if (s_adc1_cali_handle != NULL) {
        /* S31 returns a 17-bit comparator vector; channel-aware conversion is mandatory */
        return adc_cali_chan_raw_to_voltage(s_adc1_cali_handle, channel, raw, out_mv);
    }
    *out_mv = 0;
    return ESP_ERR_NOT_SUPPORTED;
}
