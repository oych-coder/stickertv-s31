#include "bsp_sdcard.h"
#include "bsp_board.h"

#include "driver/sdmmc_host.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "ff.h"
#include "sdmmc_cmd.h"

static const char *TAG = "bsp_sdcard";
static sdmmc_card_t *s_card = NULL;
static bool s_mounted = false;

esp_err_t bsp_sdcard_mount(void)
{
    if (s_mounted) {
        return ESP_OK;
    }

    esp_vfs_fat_sdmmc_mount_config_t mount_cfg = {
        .format_if_mount_failed = false,
        .max_files = 6,
        .allocation_unit_size = 16 * 1024,
    };

    /* ESP32-S31 SDMMC Slot 0 uses fixed IO MUX (GPIO20..25) with internal VDDPST_SD */
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;

    sdmmc_slot_config_t slot_cfg = SDMMC_SLOT_CONFIG_DEFAULT();
    slot_cfg.width = 4;

    esp_err_t ret = esp_vfs_fat_sdmmc_mount(BSP_SDCARD_MOUNT_POINT, &host, &slot_cfg, &mount_cfg, &s_card);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "SDMMC Slot 0 (4-bit) mount failed (%s); running in fallback mode",
                 esp_err_to_name(ret));
        return ESP_ERR_NOT_FOUND;
    }

    s_mounted = true;
    ESP_LOGI(TAG, "SD card mounted at %s (4-bit SDMMC Slot 0)", BSP_SDCARD_MOUNT_POINT);
    return ESP_OK;
}

void bsp_sdcard_unmount(void)
{
    if (!s_mounted) {
        return;
    }
    esp_vfs_fat_sdcard_unmount(BSP_SDCARD_MOUNT_POINT, s_card);
    s_card = NULL;
    s_mounted = false;
}

bool bsp_sdcard_is_mounted(void)
{
    return s_mounted;
}

uint32_t bsp_sdcard_get_free_mb(void)
{
    if (!s_mounted) {
        return 0;
    }
    FATFS *fs = NULL;
    DWORD fre_clust = 0;
    if (f_getfree("0:", &fre_clust, &fs) != FR_OK || fs == NULL) {
        return 0;
    }
    uint64_t free_bytes = (uint64_t)fre_clust * (uint64_t)fs->csize * (uint64_t)fs->ssize;
    return (uint32_t)(free_bytes / (1024ULL * 1024ULL));
}
