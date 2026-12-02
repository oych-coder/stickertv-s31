#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef BSP_SDCARD_MOUNT_POINT
#define BSP_SDCARD_MOUNT_POINT "/sdcard"
#endif

esp_err_t bsp_sdcard_mount(void);
void bsp_sdcard_unmount(void);
bool bsp_sdcard_is_mounted(void);
uint32_t bsp_sdcard_get_free_mb(void);

#ifdef __cplusplus
}
#endif
