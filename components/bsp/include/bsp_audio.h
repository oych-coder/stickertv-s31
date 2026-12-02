#pragma once

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    BSP_VOICE_EVT_NONE = 0,
    BSP_VOICE_EVT_WAKEUP,
    BSP_VOICE_EVT_CMD_NEXT,
    BSP_VOICE_EVT_CMD_VOL_UP,
    BSP_VOICE_EVT_CMD_VOL_DOWN,
} bsp_voice_evt_t;

esp_err_t bsp_audio_init(void);
bool bsp_audio_is_ready(void);
void bsp_audio_pa_enable(bool enable);

#ifdef __cplusplus
}
#endif
