#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    BSP_KEY_NONE = 0,
    BSP_KEY_AD1_UP,
    BSP_KEY_AD2_DOWN,
    BSP_KEY_AD3_LEFT,
    BSP_KEY_AD4_RIGHT,
    BSP_KEY_AD5_MENU,
    BSP_KEY_AD6_BACK,
    BSP_KEY_WAKE_OK,
    BSP_KEY_JOY_SEL,
} bsp_key_id_t;

typedef enum {
    BSP_JOY_CENTER = 0,
    BSP_JOY_LEFT,
    BSP_JOY_RIGHT,
    BSP_JOY_UP,
    BSP_JOY_DOWN,
} bsp_joy_dir_t;

typedef struct {
    int adkey_mv;
    bsp_key_id_t adkey_id;
    int joy_x_mv;
    int joy_y_mv;
    bsp_joy_dir_t joy_dir;
    bool wake_pressed;
    bool joy_sel_pressed;
    bool boot_pressed;
} bsp_input_state_t;

esp_err_t bsp_input_init(void);
esp_err_t bsp_input_sample(bsp_input_state_t *out);
const char *bsp_key_name(bsp_key_id_t key);
const char *bsp_joy_dir_name(bsp_joy_dir_t dir);

#ifdef __cplusplus
}
#endif
