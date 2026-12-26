#include "camera.h"

#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "driver/i2c.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_camera.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "storage.h"
#include "display.h"

static const char *TAG = "BOARD_CAMERA";
static bool s_camera_i2c_ready;

static esp_err_t camera_sccb_bus_start(void)
{
    if (s_camera_i2c_ready) return ESP_OK;
    const i2c_config_t cfg = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = GPIO_NUM_1,
        .scl_io_num = GPIO_NUM_2,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = 100000,
    };
    esp_err_t err = i2c_param_config(I2C_NUM_1, &cfg);
    if (err != ESP_OK) return err;
    err = i2c_driver_install(I2C_NUM_1, I2C_MODE_MASTER, 0, 0, 0);
    if (err == ESP_OK) s_camera_i2c_ready = true;
    return err;
}

static void camera_sccb_bus_stop(void)
{
    if (s_camera_i2c_ready) {
        i2c_driver_delete(I2C_NUM_1);
        s_camera_i2c_ready = false;
    }
}

static esp_err_t camera_capture_init(void)
{
    esp_err_t err = board_display_set_camera_power(true);
    if (err != ESP_OK) return err;
    vTaskDelay(pdMS_TO_TICKS(100));

    err = camera_sccb_bus_start();
    if (err != ESP_OK) goto fail_power;

    const camera_config_t cfg = {
        .pin_pwdn = -1, .pin_reset = -1,
        .pin_xclk = GPIO_NUM_5,
        .pin_sccb_sda = -1, .pin_sccb_scl = -1,
        .pin_d0 = GPIO_NUM_16, .pin_d1 = GPIO_NUM_18,
        .pin_d2 = GPIO_NUM_8, .pin_d3 = GPIO_NUM_17,
        .pin_d4 = GPIO_NUM_15, .pin_d5 = GPIO_NUM_6,
        .pin_d6 = GPIO_NUM_4, .pin_d7 = GPIO_NUM_9,
        .pin_vsync = GPIO_NUM_3, .pin_href = GPIO_NUM_46,
        .pin_pclk = GPIO_NUM_7,
        .xclk_freq_hz = 24000000,
        .ledc_timer = LEDC_TIMER_0,
        .ledc_channel = LEDC_CHANNEL_0,
        .pixel_format = PIXFORMAT_RGB565,
        .frame_size = FRAMESIZE_QVGA,
        .jpeg_quality = 12,
        .fb_count = 1,
        .fb_location = CAMERA_FB_IN_PSRAM,
        .grab_mode = CAMERA_GRAB_WHEN_EMPTY,
        .sccb_i2c_port = I2C_NUM_1,
    };

    err = esp_camera_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "GC0308 init failed: %s", esp_err_to_name(err));
        goto fail_bus;
    }

    sensor_t *sensor = esp_camera_sensor_get();
    if (sensor != NULL && sensor->id.PID == GC0308_PID && sensor->set_hmirror != NULL) {
        sensor->set_hmirror(sensor, 1);
    }
    ESP_LOGI(TAG, "GC0308 initialized on demand (QVGA RGB565, one PSRAM frame buffer)");
    return ESP_OK;

fail_bus:
    camera_sccb_bus_stop();
fail_power:
    board_display_set_camera_power(false);
    return err;
}

esp_err_t board_camera_capture_to_sd(void)
{
    if (!storage_sd_is_mounted()) {
        ESP_LOGW(TAG, "Capture cancelled: microSD is not mounted");
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t err = camera_capture_init();
    if (err != ESP_OK) return err;

    camera_fb_t *frame = esp_camera_fb_get();
    if (frame == NULL) {
        err = ESP_FAIL;
        ESP_LOGE(TAG, "GC0308 did not return a frame");
        goto cleanup;
    }

    uint8_t *jpeg = NULL;
    size_t jpeg_len = 0;
    if (frame->format == PIXFORMAT_JPEG) {
        jpeg = frame->buf;
        jpeg_len = frame->len;
    } else if (!frame2jpg(frame, 80, &jpeg, &jpeg_len)) {
        ESP_LOGE(TAG, "RGB565 to JPEG conversion failed");
        err = ESP_FAIL;
        esp_camera_fb_return(frame);
        goto cleanup;
    }

    const uint64_t stamp = (uint64_t)esp_timer_get_time();
    char temp_path[96], final_path[96];
    snprintf(temp_path, sizeof(temp_path), "/sdcard/assistant/photos/photo_%llu.jpg.tmp",
             (unsigned long long)stamp);
    snprintf(final_path, sizeof(final_path), "/sdcard/assistant/photos/photo_%llu.jpg",
             (unsigned long long)stamp);

    FILE *file = fopen(temp_path, "wb");
    if (file == NULL) {
        ESP_LOGE(TAG, "Cannot create photo file %s", temp_path);
        err = ESP_FAIL;
    } else {
        const size_t written = fwrite(jpeg, 1, jpeg_len, file);
        const bool flushed = (fflush(file) == 0) && (fsync(fileno(file)) == 0);
        const bool closed = (fclose(file) == 0);
        if (written == jpeg_len && flushed && closed && rename(temp_path, final_path) == 0) {
            ESP_LOGI(TAG, "Photo saved: %s (%u bytes)", final_path, (unsigned)jpeg_len);
            err = ESP_OK;
        } else {
            ESP_LOGE(TAG, "Photo write/commit failed; temporary file retained for inspection");
            err = ESP_FAIL;
        }
    }

    if (frame->format != PIXFORMAT_JPEG) free(jpeg);
    esp_camera_fb_return(frame);

cleanup:
    esp_camera_deinit();
    camera_sccb_bus_stop();
    {
        esp_err_t power_err = board_display_set_camera_power(false);
        if (err == ESP_OK && power_err != ESP_OK) err = power_err;
    }
    return err;
}
