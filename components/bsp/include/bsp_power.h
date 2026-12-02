#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int vbat_mv;
    uint8_t bat_pct;
    bool charging;
} bsp_power_status_t;

esp_err_t bsp_power_init(void);
esp_err_t bsp_power_read(bsp_power_status_t *out);

#ifdef __cplusplus
}
#endif
