#include "scene_mgr.h"
#include "esp_log.h"

#define SCENE_STACK_MAX 8

static const char *TAG = "scene_mgr";
static scene_t s_stack[SCENE_STACK_MAX];
static int s_top = -1;

esp_err_t scene_mgr_init(void)
{
    s_top = -1;
    ESP_LOGI(TAG, "Scene manager initialized (max_depth=%d)", SCENE_STACK_MAX);
    return ESP_OK;
}

esp_err_t scene_mgr_push(const scene_t *scene)
{
    if (scene == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_top + 1 >= SCENE_STACK_MAX) {
        return ESP_ERR_NO_MEM;
    }
    s_top++;
    s_stack[s_top] = *scene;
    if (s_stack[s_top].on_enter) {
        s_stack[s_top].on_enter(s_stack[s_top].ctx);
    }
    ESP_LOGI(TAG, "Pushed scene '%s' (depth=%d)",
             scene->name ? scene->name : "unnamed", s_top + 1);
    return ESP_OK;
}

esp_err_t scene_mgr_pop(void)
{
    if (s_top <= 0) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_stack[s_top].on_exit) {
        s_stack[s_top].on_exit(s_stack[s_top].ctx);
    }
    s_top--;
    return ESP_OK;
}

void scene_mgr_pop_to_root(void)
{
    while (s_top > 0) {
        (void)scene_mgr_pop();
    }
}

const char *scene_mgr_get_active_name(void)
{
    if (s_top < 0) {
        return "none";
    }
    return s_stack[s_top].name ? s_stack[s_top].name : "unnamed";
}

int scene_mgr_get_depth(void)
{
    return s_top + 1;
}

void scene_mgr_dispatch_event(int evt_type, int evt_arg)
{
    if (s_top >= 0 && s_stack[s_top].on_event) {
        s_stack[s_top].on_event(s_stack[s_top].ctx, evt_type, evt_arg);
    }
}

void scene_mgr_tick(uint32_t dt_ms, uint16_t *fb)
{
    if (s_top < 0) {
        return;
    }
    scene_t *cur = &s_stack[s_top];
    if (cur->on_update) {
        cur->on_update(cur->ctx, dt_ms);
    }
    if (cur->on_render && fb != NULL) {
        cur->on_render(cur->ctx, fb);
    }
}

float tween_ease_out_cubic(float t)
{
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    float f = 1.0f - t;
    return 1.0f - (f * f * f);
}

float tween_ease_out_back(float t)
{
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    const float c1 = 1.70158f;
    const float c3 = c1 + 1.0f;
    float f = t - 1.0f;
    return 1.0f + c3 * f * f * f + c1 * f * f;
}
