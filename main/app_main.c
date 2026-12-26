#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_log.h"
#include "esp_system.h"
#include "storage.h"

static const char *TAG = "MY_ASSISTANT_TEST";

static void log_device_info(void)
{
    esp_chip_info_t chip;
    uint32_t flash_size = 0;
    esp_chip_info(&chip);

    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "MY ASSISTANT - SAFE HARDWARE TEST 0.1");
    ESP_LOGI(TAG, "Chip: ESP32-S3, revision %d, cores=%d", chip.revision, chip.cores);
    ESP_LOGI(TAG, "Features: WiFi%s%s%s",
             (chip.features & CHIP_FEATURE_BT) ? ", Bluetooth" : "",
             (chip.features & CHIP_FEATURE_BLE) ? ", BLE" : "",
             (chip.features & CHIP_FEATURE_EMB_FLASH) ? ", embedded flash" : "");
    if (esp_flash_get_size(NULL, &flash_size) == ESP_OK) {
        ESP_LOGI(TAG, "Detected flash: %u bytes (%.1f MiB)",
                 (unsigned)flash_size, (double)flash_size / (1024.0 * 1024.0));
    } else {
        ESP_LOGW(TAG, "Could not query flash size");
    }
    ESP_LOGI(TAG, "Free internal heap: %u bytes", (unsigned)esp_get_free_heap_size());
    ESP_LOGI(TAG, "ESP-IDF: %s", esp_get_idf_version());
    ESP_LOGI(TAG, "========================================");
}

static void sd_non_destructive_test(void)
{
    const char *base = "/sdcard/assistant";
    const char *diag = "/sdcard/assistant/diagnostics";
    const char *path = "/sdcard/assistant/diagnostics/boot_test.txt";
    struct stat st;

    esp_err_t err = storage_sd_init();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "SD not mounted (%s). No formatting or repair was attempted.",
                 esp_err_to_name(err));
        return;
    }

    if (mkdir(base, 0775) != 0 && errno != EEXIST) {
        ESP_LOGE(TAG, "Cannot create %s: errno=%d", base, errno);
        return;
    }
    if (mkdir(diag, 0775) != 0 && errno != EEXIST) {
        ESP_LOGE(TAG, "Cannot create %s: errno=%d", diag, errno);
        return;
    }

    FILE *f = fopen(path, "a+");
    if (!f) {
        ESP_LOGE(TAG, "Cannot open SD test file: errno=%d", errno);
        return;
    }
    const char *line = "MY_ASSISTANT_TEST: SD write/read check passed\n";
    size_t written = fwrite(line, 1, strlen(line), f);
    bool flushed = (fflush(f) == 0);
    bool seeked = (fseek(f, -(long)strlen(line), SEEK_END) == 0);
    char buf[128] = {0};
    size_t n = seeked ? fread(buf, 1, strlen(line), f) : 0;
    fclose(f);

    if (written == strlen(line) && flushed && n == strlen(line) &&
        memcmp(buf, line, strlen(line)) == 0) {
        ESP_LOGI(TAG, "SD TEST PASSED: %s", path);
    } else {
        ESP_LOGE(TAG, "SD write/read verification failed (written=%u, read=%u)",
                 (unsigned)written, (unsigned)n);
        return;
    }

    if (stat("/sdcard", &st) == 0) {
        ESP_LOGI(TAG, "SD mount point is accessible");
    }
    ESP_LOGI(TAG, "SD test is non-destructive; existing files were not deleted.");
}

void app_main(void)
{
    log_device_info();
    sd_non_destructive_test();

    ESP_LOGI(TAG, "Hardware test complete. Display/audio/camera/IMU are intentionally not driven yet.");
    ESP_LOGI(TAG, "Please capture the serial log and report SD status and detected flash size.");
}
