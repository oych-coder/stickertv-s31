#include "bsp_input.h"
#include "bsp_board.h"

#include "driver/gpio.h"
#include "esp_log.h"

static const char *TAG = "bsp_input";

#if CONFIG_STICKERTV_INPUT_ADKEY_ENABLE
static bsp_key_id_t s_stable_adkey = BSP_KEY_NONE;
static bsp_key_id_t s_candidate_adkey = BSP_KEY_NONE;
static uint8_t s_adkey_cnt = 0;

static bsp_key_id_t decode_adkey_mv(int mv)
{
    /* S31 ADC1 (0dB, <=2.0V): 12k shunt-to-GND across 10k/3.3V ladder
     * Expected levels: AD1=0mV, AD2=517mV, AD3=870mV, AD4=1164mV, AD5=1414mV, AD6=1613mV, Idle=1800mV
     */
    if (mv < 260) {
        return BSP_KEY_AD1_UP;
    } else if (mv < 690) {
        return BSP_KEY_AD2_DOWN;
    } else if (mv < 1015) {
        return BSP_KEY_AD3_LEFT;
    } else if (mv < 1290) {
        return BSP_KEY_AD4_RIGHT;
    } else if (mv < 1510) {
        return BSP_KEY_AD5_MENU;
    } else if (mv < 1705) {
        return BSP_KEY_AD6_BACK;
    }
    return BSP_KEY_NONE;
}
#endif

esp_err_t bsp_input_init(void)
{
#if CONFIG_STICKERTV_INPUT_ADKEY_ENABLE || (BSP_HAS_ANALOG_JOY && CONFIG_STICKERTV_INPUT_JOY_ENABLE)
    ESP_ERROR_CHECK(bsp_adc1_init());
    adc_oneshot_unit_handle_t adc = bsp_adc1_get_handle();

    adc_oneshot_chan_cfg_t ch_cfg = {
        .atten = ADC_ATTEN_DB_0,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
#if CONFIG_STICKERTV_INPUT_ADKEY_ENABLE
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc, BSP_ADC_ADKEY_CH, &ch_cfg));
#endif
#if BSP_HAS_ANALOG_JOY && CONFIG_STICKERTV_INPUT_JOY_ENABLE
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc, BSP_ADC_JOY_HORZ_CH, &ch_cfg));
    ESP_ERROR_CHECK(adc_oneshot_config_channel(adc, BSP_ADC_JOY_VERT_CH, &ch_cfg));
#endif
#endif /* ADC1 channels enabled */

    uint64_t btn_mask = (1ULL << BSP_PIN_KEY_WAKE) | (1ULL << BSP_PIN_JOY_SEL);
#if CONFIG_STICKERTV_ONBOARD_BOOT_KEY
    if (BSP_PIN_KEY_BOOT != GPIO_NUM_NC) {
        btn_mask |= (1ULL << BSP_PIN_KEY_BOOT);
    }
#endif

    gpio_config_t btn_cfg = {
        .pin_bit_mask = btn_mask,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&btn_cfg));

    ESP_LOGI(TAG, "Input initialized (adkey_en=%d boot_key=%d WAKE=GPIO%d JOY_SEL=GPIO%d analog_joy=%d)",
#if CONFIG_STICKERTV_INPUT_ADKEY_ENABLE
             1,
#else
             0,
#endif
#if CONFIG_STICKERTV_ONBOARD_BOOT_KEY
             (BSP_PIN_KEY_BOOT != GPIO_NUM_NC) ? 1 : 0,
#else
             0,
#endif
             (int)BSP_PIN_KEY_WAKE, (int)BSP_PIN_JOY_SEL,
#if BSP_HAS_ANALOG_JOY && CONFIG_STICKERTV_INPUT_JOY_ENABLE
             1
#else
             0
#endif
             );
    return ESP_OK;
}

esp_err_t bsp_input_sample(bsp_input_state_t *out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

#if CONFIG_STICKERTV_INPUT_ADKEY_ENABLE
    int mv = 1800;
    if (bsp_adc1_read_mv(BSP_ADC_ADKEY_CH, &mv) == ESP_OK) {
        out->adkey_mv = mv;
    } else {
        out->adkey_mv = 1800;
    }

    bsp_key_id_t raw_key = decode_adkey_mv(out->adkey_mv);
    if (raw_key == s_candidate_adkey) {
        if (s_adkey_cnt < 2) {
            s_adkey_cnt++;
        }
        if (s_adkey_cnt >= 2) {
            s_stable_adkey = s_candidate_adkey;
        }
    } else {
        s_candidate_adkey = raw_key;
        s_adkey_cnt = 1;
    }
    out->adkey_id = s_stable_adkey;
#else
    out->adkey_mv = 1800;
    out->adkey_id = BSP_KEY_NONE;
#endif

#if BSP_HAS_ANALOG_JOY && CONFIG_STICKERTV_INPUT_JOY_ENABLE
    int jx = 900;
    int jy = 900;
    (void)bsp_adc1_read_mv(BSP_ADC_JOY_HORZ_CH, &jx);
    (void)bsp_adc1_read_mv(BSP_ADC_JOY_VERT_CH, &jy);
    out->joy_x_mv = jx;
    out->joy_y_mv = jy;

    /* Scaled to 0..1800mV excitation */
    if (out->joy_x_mv < 450) {
        out->joy_dir = BSP_JOY_LEFT;
    } else if (out->joy_x_mv > 1350) {
        out->joy_dir = BSP_JOY_RIGHT;
    } else if (out->joy_y_mv < 450) {
        out->joy_dir = BSP_JOY_DOWN;
    } else if (out->joy_y_mv > 1350) {
        out->joy_dir = BSP_JOY_UP;
    } else {
        out->joy_dir = BSP_JOY_CENTER;
    }
#else
    out->joy_x_mv = 900;
    out->joy_y_mv = 900;
    out->joy_dir = BSP_JOY_CENTER;
#endif

    out->wake_pressed = (gpio_get_level(BSP_PIN_KEY_WAKE) == 0);
    out->joy_sel_pressed = (gpio_get_level(BSP_PIN_JOY_SEL) == 0);
#if CONFIG_STICKERTV_ONBOARD_BOOT_KEY
    out->boot_pressed = (BSP_PIN_KEY_BOOT != GPIO_NUM_NC) && (gpio_get_level(BSP_PIN_KEY_BOOT) == 0);
#else
    out->boot_pressed = false;
#endif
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
