#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Strict 4-mode mutual exclusion arbiter protecting 512KB internal HP SRAM */
typedef enum {
    AUDIO_MODE_IDLE = 0,
    AUDIO_MODE_BT_SPEAKER,      /* Bluedroid A2DP Sink + AVRCP + ASRC (ESP-SR & Wi-Fi OFF) */
    AUDIO_MODE_LOCAL_STORY,     /* Flash/TF MP3 decode + .lrc + ASRC (BT & Wi-Fi OFF) */
    AUDIO_MODE_VOICE_INTERACT,  /* ES8388 16kHz full-duplex + ESP-SR AFE MR (BT & Wi-Fi OFF) */
    AUDIO_MODE_SUSPENDED_FOR_WIFI, /* Audio & BT suspended while lan_portal Wi-Fi is active */
} audio_engine_mode_t;

esp_err_t audio_engine_start(void);
esp_err_t audio_engine_set_mode(audio_engine_mode_t mode);
audio_engine_mode_t audio_engine_get_mode(void);

/* Radio/SRAM arbiter hooks called by lan_portal on Wi-Fi start/stop */
void audio_engine_suspend_for_wifi(void);
void audio_engine_resume_after_wifi(void);

#ifdef __cplusplus
}
#endif
