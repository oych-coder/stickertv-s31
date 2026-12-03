#include "bsp_led.h"
#include "bsp_board.h"

#include "esp_log.h"

#if CONFIG_STICKERTV_ONBOARD_RGB_LED
#include "driver/rmt_tx.h"
#include "driver/rmt_encoder.h"
#endif

static const char *TAG = "bsp_led";

#if CONFIG_STICKERTV_ONBOARD_RGB_LED

static rmt_channel_handle_t s_led_chan = NULL;
static rmt_encoder_handle_t s_bytes_enc = NULL;
static bool s_ready = false;
static uint8_t s_last_r = 0xFF;
static uint8_t s_last_g = 0xFF;
static uint8_t s_last_b = 0xFF;

esp_err_t bsp_led_init(void)
{
    if (BSP_PIN_RGB_LED == GPIO_NUM_NC) {
        s_ready = false;
        return ESP_OK;
    }
    if (s_ready) {
        return ESP_OK;
    }

    rmt_tx_channel_config_t tx_cfg = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .gpio_num = BSP_PIN_RGB_LED,
        .mem_block_symbols = 48,
        .resolution_hz = 10 * 1000 * 1000, /* 100 ns per tick */
        .trans_queue_depth = 2,
    };
    esp_err_t err = rmt_new_tx_channel(&tx_cfg, &s_led_chan);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "RMT TX channel init failed on GPIO%d (%s)",
                 (int)BSP_PIN_RGB_LED, esp_err_to_name(err));
        return err;
    }

    /* WS2812B timings @ 10MHz: T0H=0.3us(3), T0L=0.9us(9), T1H=0.9us(9), T1L=0.3us(3) */
    rmt_bytes_encoder_config_t enc_cfg = {
        .bit0 = {
            .duration0 = 3,
            .level0 = 1,
            .duration1 = 9,
            .level1 = 0,
        },
        .bit1 = {
            .duration0 = 9,
            .level0 = 1,
            .duration1 = 3,
            .level1 = 0,
        },
        .flags.msb_first = 1,
    };
    err = rmt_new_bytes_encoder(&enc_cfg, &s_bytes_enc);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "RMT bytes encoder init failed (%s)", esp_err_to_name(err));
        return err;
    }

    err = rmt_enable(s_led_chan);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "RMT enable failed (%s)", esp_err_to_name(err));
        return err;
    }

    s_ready = true;
    bsp_led_set_rgb(0, 0, 0);
    ESP_LOGI(TAG, "WS2812 RGB status LED initialized on GPIO%d", (int)BSP_PIN_RGB_LED);
    return ESP_OK;
}

bool bsp_led_is_available(void)
{
    return s_ready;
}

void bsp_led_set_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    if (!s_ready) {
        return;
    }
    if (r == s_last_r && g == s_last_g && b == s_last_b) {
        return;
    }
    s_last_r = r;
    s_last_g = g;
    s_last_b = b;

    /* WS2812 uses GRB byte order */
    uint8_t grb[3] = { g, r, b };
    rmt_transmit_config_t tx_cfg = {
        .loop_count = 0,
        .flags.eot_level = 0,
    };
    if (rmt_transmit(s_led_chan, s_bytes_enc, grb, sizeof(grb), &tx_cfg) == ESP_OK) {
        (void)rmt_tx_wait_all_done(s_led_chan, 20);
    }
}

#else

esp_err_t bsp_led_init(void)
{
    ESP_LOGI(TAG, "Onboard RGB LED disabled in Kconfig");
    return ESP_OK;
}

bool bsp_led_is_available(void)
{
    return false;
}

void bsp_led_set_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    (void)r;
    (void)g;
    (void)b;
}

#endif
