#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_vfs_fat.h"
#include "driver/i2c_master.h"
#include "driver/gpio.h"
#include "storage.h"
#include "display.h"
#include "touch.h"
#include "app_ui.h"
#include "imu.h"
#include "network.h"
#include "audio_stream.h"
#include "xiaozhi.h"

static const char *TAG = "MY_ASSISTANT_TEST";

static void log_device_info(void)
{
    esp_chip_info_t chip;
    uint32_t flash_size = 0;
    esp_chip_info(&chip);
    ESP_LOGI(TAG, "========================================");
    ESP_LOGI(TAG, "MY ASSISTANT - CAMERA + IMU + TOUCH 0.7");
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

static void i2c_bus_diagnostics(void)
{
    static const uint8_t known_addresses[] = {0x19, 0x38, 0x6A};
    i2c_master_bus_handle_t bus = NULL;
    i2c_master_bus_config_t config = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = GPIO_NUM_1,
        .scl_io_num = GPIO_NUM_2,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_LOGI(TAG, "Starting safe I2C scan: SDA=GPIO1, SCL=GPIO2");
    esp_err_t err = i2c_new_master_bus(&config, &bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "I2C bus init failed: %s", esp_err_to_name(err));
        return;
    }
    for (uint8_t address = 0x08; address <= 0x77; ++address) {
        err = i2c_master_probe(bus, address, 30);
        if (err == ESP_OK) {
            bool known = false;
            for (size_t i = 0; i < sizeof(known_addresses); ++i) {
                if (known_addresses[i] == address) { known = true; break; }
            }
            ESP_LOGI(TAG, "I2C device found at 0x%02X%s",
                     address, known ? " (documented board device address)" : "");
        }
    }
    for (size_t i = 0; i < sizeof(known_addresses); ++i) {
        err = i2c_master_probe(bus, known_addresses[i], 30);
        ESP_LOGI(TAG, "Expected 0x%02X: %s", known_addresses[i],
                 err == ESP_OK ? "DETECTED" : "not detected");
    }
    err = i2c_del_master_bus(bus);
    if (err != ESP_OK) ESP_LOGW(TAG, "I2C bus cleanup returned: %s", esp_err_to_name(err));
}

static void sd_non_destructive_test(void)
{
    static const char *const directories[] = {
        "/sdcard/assistant", "/sdcard/assistant/config", "/sdcard/assistant/memory",
        "/sdcard/assistant/notes", "/sdcard/assistant/recordings", "/sdcard/assistant/photos",
        "/sdcard/assistant/music", "/sdcard/assistant/cache", "/sdcard/assistant/backups",
        "/sdcard/assistant/logs", "/sdcard/assistant/diagnostics"
    };
    const char *path = "/sdcard/assistant/diagnostics/boot_test.txt";
    bool directories_ok = true;
    esp_err_t err = storage_sd_init();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "SD not mounted (%s). No formatting or repair was attempted.", esp_err_to_name(err));
        return;
    }
    for (size_t i = 0; i < sizeof(directories) / sizeof(directories[0]); ++i) {
        if (!ensure_directory(directories[i])) directories_ok = false;
    }
    if (!directories_ok) {
        ESP_LOGE(TAG, "One or more SD library directories could not be prepared");
        return;
    }
    FILE *f = fopen(path, "a+");
    if (!f) { ESP_LOGE(TAG, "Cannot open SD test file: errno=%d", errno); return; }
    const char *line = "MY_ASSISTANT_TEST: SD write/read check passed\n";
    size_t written = fwrite(line, 1, strlen(line), f);
    bool flushed = (fflush(f) == 0);
    bool seeked = (fseek(f, -(long)strlen(line), SEEK_END) == 0);
    char buf[128] = {0};
    size_t n = seeked ? fread(buf, 1, strlen(line), f) : 0;
    fclose(f);
    if (written == strlen(line) && flushed && n == strlen(line) && memcmp(buf, line, strlen(line)) == 0) {
        ESP_LOGI(TAG, "SD TEST PASSED: %s", path);
    } else {
        ESP_LOGE(TAG, "SD write/read verification failed (written=%u, read=%u)", (unsigned)written, (unsigned)n);
        return;
    }
    uint64_t total_bytes = 0, free_bytes = 0;
    err = esp_vfs_fat_info("/sdcard", &total_bytes, &free_bytes);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "SD capacity: %llu MiB, available: %llu MiB",
                 (unsigned long long)(total_bytes / (1024ULL * 1024ULL)),
                 (unsigned long long)(free_bytes / (1024ULL * 1024ULL)));
    } else ESP_LOGW(TAG, "Could not query SD free space: %s", esp_err_to_name(err));
    ESP_LOGI(TAG, "SD library folders initialized; existing files were not deleted.");
    ESP_LOGI(TAG, "SD test is non-destructive; automatic formatting is disabled.");
}

void app_main(void)
{
    log_device_info();
    i2c_bus_diagnostics();
    esp_err_t imu_err = board_imu_qmi8658_diagnostics();
    if (imu_err != ESP_OK) ESP_LOGW(TAG, "QMI8658 diagnostic did not complete: %s", esp_err_to_name(imu_err));
    esp_err_t display_err = board_display_st7789_test();
    if (display_err != ESP_OK) ESP_LOGE(TAG, "ST7789 display test failed: %s", esp_err_to_name(display_err));
    esp_err_t touch_err = board_touch_ft6336_diagnostics();
    if (touch_err != ESP_OK) ESP_LOGW(TAG, "Touch diagnostic did not complete: %s", esp_err_to_name(touch_err));
    sd_non_destructive_test();
    esp_err_t network_err = board_network_init();
    if (network_err != ESP_OK) ESP_LOGW(TAG, "Wi-Fi provisioning/network init failed: %s", esp_err_to_name(network_err));
    if (display_err == ESP_OK) {
        esp_err_t ui_err = app_ui_init();
        if (ui_err != ESP_OK) {
            ESP_LOGE(TAG, "LVGL UI initialization failed: %s", esp_err_to_name(ui_err));
        } else {
            esp_err_t audio_err = board_audio_stream_init();
            if (audio_err != ESP_OK) {
                ESP_LOGE(TAG, "Xiaozhi audio pipeline init failed: %s", esp_err_to_name(audio_err));
            } else {
                esp_err_t xiaozhi_err = board_xiaozhi_init();
                if (xiaozhi_err != ESP_OK) ESP_LOGE(TAG, "Xiaozhi bootstrap task failed: %s", esp_err_to_name(xiaozhi_err));
            }
        }
    }
    ESP_LOGI(TAG, "Bring-up complete: LVGL, FT6336, camera, IMU, local audio tests, Opus audio streaming and Xiaozhi cloud bootstrap are initialized where hardware is available.");
    ESP_LOGI(TAG, "Capture the serial log and report the LCD result, SD status and detected flash size.");
}
