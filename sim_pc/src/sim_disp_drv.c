#include "disp_drv.h"
#include "gfx_2d.h"
#include "esp_timer.h"

#include <string.h>

static uint16_t s_fb[2][DISP_W * DISP_H];
static uint8_t s_back_idx = 0;

static float s_fps = 60.0f;
static uint32_t s_last_render_us = 0;
static uint32_t s_frame_count = 0;
static uint32_t s_fps_frames = 0;
static int64_t s_fps_window_start_us = 0;

esp_err_t disp_drv_init(void)
{
    memset(s_fb, 0, sizeof(s_fb));
    s_back_idx = 0;
    s_fps_window_start_us = esp_timer_get_time();
    return ESP_OK;
}

uint16_t *disp_drv_get_back_buffer(void)
{
    return s_fb[s_back_idx];
}

void disp_drv_swap_and_flush(uint32_t render_us)
{
    s_back_idx ^= 1U;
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

/* Convert byte-swapped SPI RGB565 front buffer into little-endian ARGB8888 for SDL2 */
void sim_disp_copy_argb8888(uint32_t *dst_argb)
{
    const uint16_t *front = s_fb[s_back_idx ^ 1U];
    for (int i = 0; i < DISP_W * DISP_H; i++) {
        uint16_t c = gfx_swap16(front[i]);
        uint8_t r5 = (uint8_t)((c >> 11) & 0x1F);
        uint8_t g6 = (uint8_t)((c >> 5) & 0x3F);
        uint8_t b5 = (uint8_t)(c & 0x1F);
        uint8_t r8 = (uint8_t)((r5 << 3) | (r5 >> 2));
        uint8_t g8 = (uint8_t)((g6 << 2) | (g6 >> 4));
        uint8_t b8 = (uint8_t)((b5 << 3) | (b5 >> 2));
        dst_argb[i] = 0xFF000000U | ((uint32_t)r8 << 16) | ((uint32_t)g8 << 8) | (uint32_t)b8;
    }
}
