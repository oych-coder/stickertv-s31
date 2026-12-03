#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_SCENE_REQ_HOME = 0,
    APP_SCENE_REQ_SELFTEST,
    APP_SCENE_REQ_WEB_PORTAL,
    APP_SCENE_REQ_POP,
    APP_SCENE_REQ_WEB_SELFTEST,
} app_scene_req_t;

void app_ctrl_request_scene(app_scene_req_t req);
void app_ctrl_set_telemetry(bool enable, uint32_t period_ms);
void app_ctrl_get_telemetry(bool *out_enable, uint32_t *out_period_ms);
void app_ctrl_set_led_override(bool override_en, uint8_t r, uint8_t g, uint8_t b);

esp_err_t dev_cli_start(void);

#ifdef __cplusplus
}
#endif
