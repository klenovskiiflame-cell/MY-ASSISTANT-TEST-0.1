#include "camera.h"

#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "driver/i2c_master.h"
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
static i2c_master_bus_handle_t s_camera_bus;
static bool s_camera_owns_bus;
static bool s_camera_busy;

static esp_err_t camera_sccb_bus_start(void)
{
    if (s_camera_bus != NULL) return ESP_OK;
    esp_err_t err = i2c_master_get_bus_handle(I2C_NUM_0, &s_camera_bus);
    if (err == ESP_OK) {
        s_camera_owns_bus = false;
        return ESP_OK;
    }
    const i2c_master_bus_config_t cfg = {
        .i2c_port = I2C_NUM_0, .sda_io_num = GPIO_NUM_1, .scl_io_num = GPIO_NUM_2,
        .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    err = i2c_new_master_bus(&cfg, &s_camera_bus);
    if (err == ESP_OK) s_camera_owns_bus = true;
    return err;
}

/* Change only PCA9557 IO2 (DVP_PWDN); preserve LCD_CS and PA_EN. */
static esp_err_t camera_set_power(bool enabled)
{
    if (s_camera_bus == NULL) return ESP_ERR_INVALID_STATE;
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = 0x19, .scl_speed_hz = 100000,
    };
    i2c_master_dev_handle_t dev = NULL;
    esp_err_t err = i2c_master_bus_add_device(s_camera_bus, &cfg, &dev);
    uint8_t reg = 0x01;
    uint8_t value = 0;
    if (err == ESP_OK) err = i2c_master_transmit_receive(dev, &reg, 1, &value, 1, 1000);
    if (err == ESP_OK) {
        value = enabled ? (uint8_t)(value & (uint8_t)~0x04) : (uint8_t)(value | 0x04);
        const uint8_t write_data[] = {0x01, value};
        err = i2c_master_transmit(dev, write_data, sizeof(write_data), 1000);
    }
    if (dev != NULL) {
        const esp_err_t cleanup = i2c_master_bus_rm_device(dev);
        if (err == ESP_OK) err = cleanup;
    }
    return err;
}

static void camera_sccb_bus_stop(void)
{
    if (s_camera_bus != NULL && s_camera_owns_bus) i2c_del_master_bus(s_camera_bus);
    s_camera_bus = NULL;
    s_camera_owns_bus = false;
}

static esp_err_t camera_capture_init(void)
{
    esp_err_t err = camera_sccb_bus_start();
    if (err != ESP_OK) return err;
    err = camera_set_power(true);
    if (err != ESP_OK) goto fail_bus;
    vTaskDelay(pdMS_TO_TICKS(100));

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
        .sccb_i2c_port = I2C_NUM_0,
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
    camera_set_power(false);
    camera_sccb_bus_stop();
    return err;
}

static esp_err_t save_jpeg_to_sd(const uint8_t *jpeg, size_t jpeg_len)
{
    const uint64_t stamp = (uint64_t)esp_timer_get_time();
    char temp_path[96], final_path[96];
    snprintf(temp_path, sizeof(temp_path), "/sdcard/assistant/photos/photo_%llu.jpg.tmp",
             (unsigned long long)stamp);
    snprintf(final_path, sizeof(final_path), "/sdcard/assistant/photos/photo_%llu.jpg",
             (unsigned long long)stamp);

    FILE *file = fopen(temp_path, "wb");
    if (file == NULL) {
        ESP_LOGE(TAG, "Cannot create photo file %s", temp_path);
        return ESP_FAIL;
    }
    const size_t written = fwrite(jpeg, 1, jpeg_len, file);
    const bool flushed = (fflush(file) == 0) && (fsync(fileno(file)) == 0);
    const bool closed = (fclose(file) == 0);
    if (written == jpeg_len && flushed && closed && rename(temp_path, final_path) == 0) {
        ESP_LOGI(TAG, "Photo saved: %s (%u bytes)", final_path, (unsigned)jpeg_len);
        return ESP_OK;
    }
    ESP_LOGE(TAG, "Photo write/commit failed");
    unlink(temp_path);
    return ESP_FAIL;
}

static esp_err_t camera_capture_internal(bool save_to_sd, uint8_t **out_jpeg, size_t *out_len)
{
    if (out_jpeg != NULL) *out_jpeg = NULL;
    if (out_len != NULL) *out_len = 0;
    if (__atomic_exchange_n(&s_camera_busy, true, __ATOMIC_ACQUIRE)) {
        ESP_LOGW(TAG, "Camera is already busy");
        return ESP_ERR_INVALID_STATE;
    }
    if (save_to_sd && !storage_sd_is_mounted()) {
        ESP_LOGW(TAG, "Capture cancelled: microSD is not mounted");
        __atomic_store_n(&s_camera_busy, false, __ATOMIC_RELEASE);
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t err = camera_capture_init();
    if (err != ESP_OK) {
        __atomic_store_n(&s_camera_busy, false, __ATOMIC_RELEASE);
        return err;
    }

    camera_fb_t *frame = NULL;
    uint8_t *jpeg = NULL;
    size_t jpeg_len = 0;
    bool jpeg_owned = false;

    frame = esp_camera_fb_get();
    if (frame == NULL) {
        ESP_LOGE(TAG, "GC0308 did not return a frame");
        err = ESP_FAIL;
        goto cleanup;
    }
    if (frame->format == PIXFORMAT_JPEG) {
        jpeg = frame->buf;
        jpeg_len = frame->len;
    } else {
        if (!frame2jpg(frame, 80, &jpeg, &jpeg_len)) {
            ESP_LOGE(TAG, "RGB565 to JPEG conversion failed");
            err = ESP_FAIL;
            goto cleanup;
        }
        jpeg_owned = true;
    }

    if (save_to_sd) {
        err = save_jpeg_to_sd(jpeg, jpeg_len);
        if (err != ESP_OK) goto cleanup;
    }
    if (out_jpeg != NULL) {
        uint8_t *copy = (uint8_t *)malloc(jpeg_len);
        if (copy == NULL) {
            err = ESP_ERR_NO_MEM;
            goto cleanup;
        }
        memcpy(copy, jpeg, jpeg_len);
        *out_jpeg = copy;
        if (out_len != NULL) *out_len = jpeg_len;
    }
    err = ESP_OK;

cleanup:
    if (jpeg_owned) free(jpeg);
    if (frame != NULL) esp_camera_fb_return(frame);
    esp_camera_deinit();
    {
        const esp_err_t power_err = camera_set_power(false);
        if (err == ESP_OK && power_err != ESP_OK) err = power_err;
    }
    camera_sccb_bus_stop();
    if (err != ESP_OK && out_jpeg != NULL && *out_jpeg != NULL) {
        free(*out_jpeg);
        *out_jpeg = NULL;
        if (out_len != NULL) *out_len = 0;
    }
    __atomic_store_n(&s_camera_busy, false, __ATOMIC_RELEASE);
    return err;
}

esp_err_t board_camera_capture_to_sd(void)
{
    return camera_capture_internal(true, NULL, NULL);
}

esp_err_t board_camera_capture_jpeg(uint8_t **jpeg_data, size_t *jpeg_len)
{
    if (jpeg_data == NULL || jpeg_len == NULL) return ESP_ERR_INVALID_ARG;
    /* Save a copy when SD is available; cloud vision still works without an SD card. */
    return camera_capture_internal(storage_sd_is_mounted(), jpeg_data, jpeg_len);
}

void board_camera_free_jpeg(uint8_t *jpeg_data)
{
    free(jpeg_data);
}
