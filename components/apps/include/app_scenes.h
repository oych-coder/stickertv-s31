#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "bsp_input.h"
#include "scene_mgr.h"

#ifdef __cplusplus
extern "C" {
#endif

const scene_t *app_home_clock_get_scene(void);
const scene_t *app_selftest_get_scene(void);
const scene_t *app_web_portal_get_scene(void);

void app_scenes_set_telemetry(const bsp_input_state_t *input,
                              int vbat_mv, uint8_t bat_pct,
                              bool sd_mounted, uint32_t psram_mb);
void app_selftest_update_telemetry(const bsp_input_state_t *input,
                                   int vbat_mv, uint8_t bat_pct,
                                   bool sd_mounted, uint32_t psram_mb);

#ifdef __cplusplus
}
#endif
