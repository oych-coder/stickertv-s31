#include "disp_drv.h"
#include "bsp_board.h"
#include "gfx_2d.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_io_spi.h"
#include "esp_lcd_panel_commands.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "disp_drv";

/* Static 2 x 40KB Ping-Pong framebuffers in internal DMA-capable SRAM (64B L1 D-Cache aligned for S31) */
DMA_ATTR __attribute__((aligned(64))) static uint16_t s_fb[2][DISP_W * DISP_H];
static uint8_t s_back_idx = 0;

static esp_lcd_panel_io_handle_t s_io_handle = NULL;
static SemaphoreHandle_t s_tx_done_sem = NULL;
static bool s_tx_pending = false;

static float s_fps = 0.0f;
static uint32_t s_last_render_us = 0;
static uint32_t s_frame_count = 0;
static uint32_t s_fps_frames = 0;
static int64_t s_fps_window_start_us = 0;

static bool IRAM_ATTR on_color_trans_done(esp_lcd_panel_io_handle_t panel_io,
                                          esp_lcd_panel_io_event_data_t *edata,
                                          void *user_ctx)
{
    BaseType_t high_task_awoken = pdFALSE;
    if (s_tx_done_sem != NULL) {
        xSemaphoreGiveFromISR(s_tx_done_sem, &high_task_awoken);
    }
    return (high_task_awoken == pdTRUE);
}

static void lcd_send_cmd(uint8_t cmd, const void *param, size_t param_size)
{
    ESP_ERROR_CHECK(esp_lcd_panel_io_tx_param(s_io_handle, cmd, param, param_size));
}

static void lcd_hw_reset(void)
{
    gpio_config_t rst_cfg = {
        .pin_bit_mask = (1ULL << BSP_PIN_LCD_RST),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&rst_cfg));
    gpio_set_level(BSP_PIN_LCD_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(BSP_PIN_LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(120));
}

static void init_st7735s(void)
{
    lcd_send_cmd(LCD_CMD_SWRESET, NULL, 0);
    vTaskDelay(pdMS_TO_TICKS(120));
    lcd_send_cmd(LCD_CMD_SLPOUT, NULL, 0);
    vTaskDelay(pdMS_TO_TICKS(120));

    uint8_t colmod = 0x05; /* 16-bit RGB565 */
    lcd_send_cmd(LCD_CMD_COLMOD, &colmod, 1);

    uint8_t madctl = 0xC0; /* Portrait RGB */
    lcd_send_cmd(LCD_CMD_MADCTL, &madctl, 1);

    lcd_send_cmd(LCD_CMD_DISPON, NULL, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
}

esp_err_t disp_drv_init(void)
{
    s_tx_done_sem = xSemaphoreCreateBinary();
    if (s_tx_done_sem == NULL) {
        return ESP_ERR_NO_MEM;
    }

    spi_bus_config_t bus_cfg = {
        .mosi_io_num = BSP_PIN_LCD_MOSI,
        .miso_io_num = -1,
        .sclk_io_num = BSP_PIN_LCD_SCK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = DISP_FB_BYTES + 16,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus_cfg, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_spi_config_t io_cfg = {
        .dc_gpio_num = BSP_PIN_LCD_DC,
        .cs_gpio_num = BSP_PIN_LCD_CS,
        .pclk_hz = 40 * 1000 * 1000,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .spi_mode = 0,
        .trans_queue_depth = 4,
        .on_color_trans_done = on_color_trans_done,
        .user_ctx = NULL,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &io_cfg, &s_io_handle));

    lcd_hw_reset();

    init_st7735s();
    ESP_LOGI(TAG, "Display initialized (ST7735S 128x160, static 2x%uB DMA SRAM, 64B aligned)",
             (unsigned)DISP_FB_BYTES);

    s_fps_window_start_us = esp_timer_get_time();
    return ESP_OK;
}

uint16_t *disp_drv_get_back_buffer(void)
{
    return s_fb[s_back_idx];
}

void disp_drv_swap_and_flush(uint32_t render_us)
{
    /* Wait for previous DMA flush of the front buffer to complete */
    if (s_tx_pending) {
        xSemaphoreTake(s_tx_done_sem, portMAX_DELAY);
        s_tx_pending = false;
    }

    uint16_t *flush_buf = s_fb[s_back_idx];
    s_back_idx ^= 1U;

    const uint16_t x0 = 0;
    const uint16_t y0 = 0;
    const uint16_t x1 = x0 + DISP_W - 1;
    const uint16_t y1 = y0 + DISP_H - 1;

    uint8_t caset[4] = { (uint8_t)(x0 >> 8), (uint8_t)x0, (uint8_t)(x1 >> 8), (uint8_t)x1 };
    uint8_t raset[4] = { (uint8_t)(y0 >> 8), (uint8_t)y0, (uint8_t)(y1 >> 8), (uint8_t)y1 };

    ESP_ERROR_CHECK(esp_lcd_panel_io_tx_param(s_io_handle, LCD_CMD_CASET, caset, 4));
    ESP_ERROR_CHECK(esp_lcd_panel_io_tx_param(s_io_handle, LCD_CMD_RASET, raset, 4));

    s_tx_pending = true;
    ESP_ERROR_CHECK(esp_lcd_panel_io_tx_color(s_io_handle, LCD_CMD_RAMWR, flush_buf, DISP_FB_BYTES));

    s_last_render_us = render_us;
    s_frame_count++;
    s_fps_frames++;

    int64_t now_us = esp_timer_get_time();
    int64_t elapsed_us = now_us - s_fps_window_start_us;
    if (elapsed_us >= 500000) {
        s_fps = (float)s_fps_frames * 1000000.0f / (float)elapsed_us;
        s_fps_frames = 0;
        s_fps_window_start_us = now_us;
    }
}

void disp_drv_get_stats(disp_stats_t *out)
{
    if (out != NULL) {
        out->fps = s_fps;
        out->last_render_us = s_last_render_us;
        out->frame_count = s_frame_count;
    }
}
