#include "imu.h"

#include <stdint.h>
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define QMI8658_ADDR 0x6A
#define REG_WHO_AM_I 0x00
#define REG_CTRL1 0x02
#define REG_CTRL2 0x03
#define REG_CTRL3 0x04
#define REG_CTRL7 0x08
#define REG_STATUS0 0x2E
#define REG_AX_L 0x35
#define REG_RESET 0x60

static const char *TAG = "BOARD_IMU";

static esp_err_t reg_write(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t value)
{
    const uint8_t data[] = {reg, value};
    return i2c_master_transmit(dev, data, sizeof(data), 1000);
}

static esp_err_t reg_read(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t *data, size_t len)
{
    return i2c_master_transmit_receive(dev, &reg, 1, data, len, 1000);
}

esp_err_t board_imu_qmi8658_diagnostics(void)
{
    i2c_master_bus_handle_t bus = NULL;
    i2c_master_dev_handle_t dev = NULL;
    const i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = GPIO_NUM_1,
        .scl_io_num = GPIO_NUM_2,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t err = i2c_new_master_bus(&bus_cfg, &bus);
    if (err != ESP_OK) return err;

    const i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = QMI8658_ADDR,
        .scl_speed_hz = 100000,
    };
    err = i2c_master_bus_add_device(bus, &dev_cfg, &dev);
    if (err != ESP_OK) goto cleanup;

    uint8_t id = 0;
    err = reg_read(dev, REG_WHO_AM_I, &id, 1);
    if (err != ESP_OK) goto cleanup;
    if (id != 0x05) {
        ESP_LOGW(TAG, "QMI8658 not confirmed: WHO_AM_I=0x%02X (expected 0x05)", id);
        err = ESP_ERR_NOT_FOUND;
        goto cleanup;
    }
    ESP_LOGI(TAG, "QMI8658 detected (WHO_AM_I=0x05); applying documented accel/gyro setup");

    err = reg_write(dev, REG_RESET, 0xB0);
    if (err != ESP_OK) goto cleanup;
    vTaskDelay(pdMS_TO_TICKS(10));
    err = reg_write(dev, REG_CTRL1, 0x40); /* auto-increment */
    if (err == ESP_OK) err = reg_write(dev, REG_CTRL7, 0x03); /* enable accel + gyro */
    if (err == ESP_OK) err = reg_write(dev, REG_CTRL2, 0x95); /* accel ±4g, 250 Hz */
    if (err == ESP_OK) err = reg_write(dev, REG_CTRL3, 0xD5); /* gyro 512 dps, 250 Hz */
    if (err != ESP_OK) goto cleanup;

    bool sample_ready = false;
    for (int attempt = 0; attempt < 20; ++attempt) {
        uint8_t status = 0;
        err = reg_read(dev, REG_STATUS0, &status, 1);
        if (err != ESP_OK) goto cleanup;
        if ((status & 0x03) == 0x03) {
            sample_ready = true;
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    if (sample_ready) {
        uint8_t raw[12];
        err = reg_read(dev, REG_AX_L, raw, sizeof(raw));
        if (err != ESP_OK) goto cleanup;
        int16_t v[6];
        for (int i = 0; i < 6; ++i) v[i] = (int16_t)((uint16_t)raw[2*i] | ((uint16_t)raw[2*i+1] << 8));
        ESP_LOGI(TAG, "QMI8658 raw accel=[%d,%d,%d] gyro=[%d,%d,%d]",
                 v[0], v[1], v[2], v[3], v[4], v[5]);
    } else {
        ESP_LOGW(TAG, "QMI8658 detected/configured; first sample not ready during startup window");
    }

cleanup:
    if (dev != NULL) {
        esp_err_t e = i2c_master_bus_rm_device(dev);
        if (err == ESP_OK) err = e;
    }
    if (bus != NULL) {
        esp_err_t e = i2c_del_master_bus(bus);
        if (err == ESP_OK) err = e;
    }
    return err;
}
