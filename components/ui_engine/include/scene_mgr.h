#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct scene_s scene_t;

struct scene_s {
    const char *name;
    void (*on_enter)(void *ctx);
    void (*on_exit)(void *ctx);
    void (*on_update)(void *ctx, uint32_t dt_ms);
    void (*on_render)(void *ctx, uint16_t *fb);
    void (*on_event)(void *ctx, int evt_type, int evt_arg);
    void *ctx;
};

esp_err_t scene_mgr_init(void);
esp_err_t scene_mgr_push(const scene_t *scene);
esp_err_t scene_mgr_pop(void);
void scene_mgr_pop_to_root(void);
const char *scene_mgr_get_active_name(void);
int scene_mgr_get_depth(void);
void scene_mgr_dispatch_event(int evt_type, int evt_arg);
void scene_mgr_tick(uint32_t dt_ms, uint16_t *fb);

/* Tween easing helpers (t in [0.0, 1.0]) */
float tween_ease_out_cubic(float t);
float tween_ease_out_back(float t);

#ifdef __cplusplus
}
#endif
