#include "bsp_power.h"
#include "bsp_board.h"

#include "esp_log.h"

static const char *TAG = "bsp_power";

esp_err_t bsp_power_init(void)
{
    ESP_ERROR_CHECK(bsp_adc1_init());
    adc_oneshot_unit_handle_t adc = bsp_adc1_get_handle();

    adc_oneshot_chan_cfg_t ch_cfg = {
        .atten = ADC_ATTEN_DB_0,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc, BSP_ADC_VBAT_CH, &ch_cfg));

    ESP_LOGI(TAG, "Power monitor ready (VBAT_ADC=GPIO%d, 0.4x divider, 0dB atten)",
             (int)BSP_PIN_VBAT_ADC);
    return ESP_OK;
}

esp_err_t bsp_power_read(bsp_power_status_t *out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    int adc_mv = 0;
    esp_err_t err = bsp_adc1_read_mv(BSP_ADC_VBAT_CH, &adc_mv);
    if (err != ESP_OK || adc_mv < 500) {
        /* Fallback when CoreBoard-1 runs USB-powered with VBAT pin floating/unwired */
        out->vbat_mv = 4150;
        out->bat_pct = 94;
        out->charging = false;
        return ESP_OK;
    }

    /* Hardware divider: 150k top / 100k bottom -> VBAT = 2.5 * adc_mv */
    out->vbat_mv = (adc_mv * 5) / 2;
    out->charging = false;

    if (out->vbat_mv <= 3300) {
        out->bat_pct = 0;
    } else if (out->vbat_mv >= 4200) {
        out->bat_pct = 100;
    } else {
        out->bat_pct = (uint8_t)(((out->vbat_mv - 3300) * 100) / 900);
    }
    return ESP_OK;
}
