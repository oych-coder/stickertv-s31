#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "driver/gpio.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"

#if CONFIG_STICKERTV_TARGET_S31_MINITOO_V1
#include "bsp_pins_s31_minitoo.h"
#else
#include "bsp_pins_s31_coreboard.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define BSP_ADC_UNIT            ADC_UNIT_1

esp_err_t bsp_board_init(void);
const char *bsp_board_target_name(void);
void bsp_board_set_backlight(uint8_t percent);

/* Shared ADC1 handle & S31 channel-aware calibrated voltage helper (0dB, 0~2000mV) */
esp_err_t bsp_adc1_init(void);
adc_oneshot_unit_handle_t bsp_adc1_get_handle(void);
esp_err_t bsp_adc1_read_mv(adc_channel_t channel, int *out_mv);

#ifdef __cplusplus
}
#endif
