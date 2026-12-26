#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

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
    ESP_LOGI(TAG, "MY ASSISTANT - SAFE HARDWARE TEST 0.2");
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

static bool ensure_directory(const char *path)
{
    if (mkdir(path, 0775) == 0 || errno == EEXIST) {
        struct stat st;
        if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
            ESP_LOGI(TAG, "SD directory ready: %s", path);
            return true;
        }
    }

    ESP_LOGE(TAG, "Cannot create/check directory %s: errno=%d", path, errno);
    return false;
}

static void sd_non_destructive_test(void)
{
    static const char *const directories[] = {
        "/sdcard/assistant",
        "/sdcard/assistant/config",
        "/sdcard/assistant/memory",
        "/sdcard/assistant/notes",
        "/sdcard/assistant/recordings",
        "/sdcard/assistant/photos",
        "/sdcard/assistant/music",
        "/sdcard/assistant/cache",
        "/sdcard/assistant/backups",
        "/sdcard/assistant/logs",
        "/sdcard/assistant/diagnostics"
    };
    const char *path = "/sdcard/assistant/diagnostics/boot_test.txt";
    struct statvfs fs;
    bool directories_ok = true;

    esp_err_t err = storage_sd_init();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "SD not mounted (%s). No formatting or repair was attempted.",
                 esp_err_to_name(err));
        return;
    }

    for (size_t i = 0; i < sizeof(directories) / sizeof(directories[0]); ++i) {
        if (!ensure_directory(directories[i])) {
            directories_ok = false;
        }
    }

    if (!directories_ok) {
        ESP_LOGE(TAG, "One or more SD library directories could not be prepared");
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

    if (statvfs("/sdcard", &fs) == 0) {
        unsigned long long total = (unsigned long long)fs.f_blocks * fs.f_frsize;
        unsigned long long free_bytes = (unsigned long long)fs.f_bavail * fs.f_frsize;
        ESP_LOGI(TAG, "SD capacity: %llu MiB, available: %llu MiB",
                 total / (1024ULL * 1024ULL), free_bytes / (1024ULL * 1024ULL));
    } else {
        ESP_LOGW(TAG, "Could not query SD free space: errno=%d", errno);
    }

    ESP_LOGI(TAG, "SD library folders initialized; existing files were not deleted.");
    ESP_LOGI(TAG, "SD test is non-destructive; automatic formatting is disabled.");
}

void app_main(void)
{
    log_device_info();
    sd_non_destructive_test();

    ESP_LOGI(TAG, "Hardware test complete. Display/audio/camera/IMU are not enabled in this build.");
    ESP_LOGI(TAG, "Capture the serial log and report SD status and detected flash size.");
}
