#pragma once

#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DISP_W 128
#define DISP_H 160
#define DISP_FB_BYTES (DISP_W * DISP_H * sizeof(uint16_t)) /* 40,960 bytes */

typedef struct {
    float fps;
    uint32_t last_render_us;
    uint32_t frame_count;
} disp_stats_t;

esp_err_t disp_drv_init(void);
uint16_t *disp_drv_get_back_buffer(void);
void disp_drv_swap_and_flush(uint32_t render_us);
void disp_drv_get_stats(disp_stats_t *out);

#ifdef __cplusplus
}
#endif
