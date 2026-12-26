#include "storage.h"
#include <stdbool.h>
#include <stdio.h>
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"

static const char *TAG = "storage_sd";
static sdmmc_card_t *s_card;
static bool s_mounted;

// LCKFB SZPI ESP32-S3 TF slot: native SDMMC 1-bit wiring documented by LCKFB.
#define PIN_SD_CLK GPIO_NUM_47
#define PIN_SD_CMD GPIO_NUM_48
#define PIN_SD_D0  GPIO_NUM_21

bool storage_sd_is_mounted(void) { return s_mounted; }

esp_err_t storage_sd_init(void)
{
    if (s_mounted) return ESP_OK;

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.max_freq_khz = SDMMC_FREQ_DEFAULT;

    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 1;
    slot.clk = PIN_SD_CLK;
    slot.cmd = PIN_SD_CMD;
    slot.d0 = PIN_SD_D0;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

    // Intentionally disable auto-format: a failed mount must never erase user data.
    esp_vfs_fat_mount_config_t mount_cfg = {
        .format_if_mount_failed = false,
        .max_files = 12,
        .allocation_unit_size = 16 * 1024,
    };

    esp_err_t err = esp_vfs_fat_sdmmc_mount(STORAGE_SD_MOUNT_POINT, &host, &slot,
                                             &mount_cfg, &s_card);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "SD mount failed: %s (check FAT32, card seating and pin mapping)", esp_err_to_name(err));
        s_card = NULL;
        return err;
    }

    s_mounted = true;
    sdmmc_card_print_info(stdout, s_card);
    return ESP_OK;
}

esp_err_t storage_sd_deinit(void)
{
    if (!s_mounted) return ESP_OK;
    esp_err_t err = esp_vfs_fat_sdcard_unmount(STORAGE_SD_MOUNT_POINT, s_card);
    if (err == ESP_OK) {
        s_card = NULL;
        s_mounted = false;
    }
    return err;
}
