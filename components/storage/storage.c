
#include "storage.h"

#include <stdbool.h>
#include <stdio.h>

#include "esp_err.h"
#include "esp_log.h"

#include "driver/gpio.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"

static const char *TAG = "storage_sd";

static sdmmc_card_t *s_card = NULL;
static bool s_mounted = false;

// LCKFB ESP32-S3 TF card slot
// Native SDMMC, 1-bit mode

#define PIN_SD_CLK GPIO_NUM_47
#define PIN_SD_CMD GPIO_NUM_48
#define PIN_SD_D0  GPIO_NUM_21

bool storage_sd_is_mounted(void)
{
    return s_mounted;
}

esp_err_t storage_sd_init(void)
{
    if (s_mounted) {
        return ESP_OK;
    }

    // SDMMC host configuration
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();

    host.max_freq_khz = SDMMC_FREQ_DEFAULT;

    // SDMMC slot configuration
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();

    slot.width = 1;

    slot.clk = PIN_SD_CLK;
    slot.cmd = PIN_SD_CMD;
    slot.d0 = PIN_SD_D0;

    // FAT filesystem mount configuration
    // Never format the card automatically.
    esp_vfs_fat_mount_config_t mount_cfg = {
        .format_if_mount_failed = false,
        .max_files = 12,
        .allocation_unit_size = 16 * 1024,
    };

    // Mount SD card
    esp_err_t err = esp_vfs_fat_sdmmc_mount(
        STORAGE_SD_MOUNT_POINT,
        &host,
        &slot,
        &mount_cfg,
        &s_card
    );

    if (err != ESP_OK) {
        ESP_LOGE(
            TAG,
            "SD mount failed: %s",
            esp_err_to_name(err)
        );

        s_card = NULL;
        s_mounted = false;

        return err;
    }

    s_mounted = true;

    ESP_LOGI(TAG, "SD card mounted successfully");

    sdmmc_card_print_info(stdout, s_card);

    return ESP_OK;
}

esp_err_t storage_sd_deinit(void)
{
    if (!s_mounted || s_card == NULL) {
        return ESP_OK;
    }

    esp_err_t err = esp_vfs_fat_sdcard_unmount(
        STORAGE_SD_MOUNT_POINT,
        s_card
    );

    if (err == ESP_OK) {
        s_card = NULL;
        s_mounted = false;

        ESP_LOGI(TAG, "SD card unmounted successfully");
    } else {
        ESP_LOGE(
            TAG,
            "SD unmount failed: %s",
            esp_err_to_name(err)
        );
    }

    return err;
}
