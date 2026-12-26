#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "driver/i2c_master.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "touch.h"

#define TOUCH_I2C_ADDR 0x38
#define TOUCH_REG_TD_STATUS 0x02
#define TOUCH_REG_CHIP_ID 0xA3
#define TOUCH_REG_VENDOR_ID 0xA8
#define TOUCH_X_MAX 320
#define TOUCH_Y_MAX 240

static const char *TAG = "BOARD_TOUCH";
static i2c_master_bus_handle_t s_touch_bus;
static i2c_master_dev_handle_t s_touch_dev;
static lv_indev_drv_t s_lvgl_indev_drv;
static lv_indev_t *s_lvgl_indev;

static esp_err_t touch_read_register(i2c_master_dev_handle_t dev,
                                     uint8_t reg,
                                     uint8_t *data,
                                     size_t length)
{
    return i2c_master_transmit_receive(dev, &reg, 1, data, length, 1000);
}

static esp_err_t touch_bus_open(i2c_master_bus_handle_t *bus,
                                i2c_master_dev_handle_t *dev)
{
    const i2c_master_bus_config_t bus_config = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = GPIO_NUM_1,
        .scl_io_num = GPIO_NUM_2,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t err = i2c_new_master_bus(&bus_config, bus);
    if (err != ESP_OK) return err;

    const i2c_device_config_t dev_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = TOUCH_I2C_ADDR,
        .scl_speed_hz = 100000,
    };
    err = i2c_master_bus_add_device(*bus, &dev_config, dev);
    if (err != ESP_OK) {
        i2c_del_master_bus(*bus);
        *bus = NULL;
    }
    return err;
}

esp_err_t board_touch_ft6336_diagnostics(void)
{
    i2c_master_bus_handle_t bus = NULL;
    i2c_master_dev_handle_t dev = NULL;
    esp_err_t err = touch_bus_open(&bus, &dev);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "I2C bus/device init failed: %s", esp_err_to_name(err));
        return err;
    }

    err = i2c_master_probe(bus, TOUCH_I2C_ADDR, 100);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "No touch controller ACK at 0x%02X: %s",
                 TOUCH_I2C_ADDR, esp_err_to_name(err));
        goto cleanup;
    }

    uint8_t chip_id = 0;
    uint8_t vendor_id = 0;
    err = touch_read_register(dev, TOUCH_REG_CHIP_ID, &chip_id, 1);
    if (err == ESP_OK) err = touch_read_register(dev, TOUCH_REG_VENDOR_ID, &vendor_id, 1);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Touch identity register read failed: %s", esp_err_to_name(err));
        goto cleanup;
    }
    ESP_LOGI(TAG, "Touch ACK at 0x38; raw chip ID=0x%02X, vendor ID=0x%02X",
             chip_id, vendor_id);

    /* Read-only polling: no reset pin changes and no controller configuration writes. */
    bool contact_seen = false;
    for (int sample = 0; sample < 20; ++sample) {
        uint8_t frame[5] = {0};
        err = touch_read_register(dev, TOUCH_REG_TD_STATUS, frame, sizeof(frame));
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Touch data read failed: %s", esp_err_to_name(err));
            goto cleanup;
        }

        const uint8_t touch_count = frame[0] & 0x0F;
        if (touch_count > 0 && touch_count <= 2) {
            const uint8_t event = (frame[1] >> 6) & 0x03;
            const uint16_t raw_x = ((uint16_t)(frame[1] & 0x0F) << 8) | frame[2];
            const uint16_t raw_y = ((uint16_t)(frame[3] & 0x0F) << 8) | frame[4];
            ESP_LOGI(TAG, "Touch detected: points=%u event=%u raw_x=%u raw_y=%u",
                     touch_count, event, raw_x, raw_y);
            contact_seen = true;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    if (!contact_seen) {
        ESP_LOGI(TAG, "FT6336 responded; no finger contact during the 2-second startup sampling window");
    }

cleanup:
    if (dev != NULL) {
        esp_err_t cleanup_err = i2c_master_bus_rm_device(dev);
        if (err == ESP_OK) err = cleanup_err;
    }
    if (bus != NULL) {
        esp_err_t cleanup_err = i2c_del_master_bus(bus);
        if (err == ESP_OK) err = cleanup_err;
    }
    return err;
}

static void ft6336_lvgl_read(lv_indev_drv_t *drv, lv_indev_data_t *data)
{
    (void)drv;
    uint8_t frame[5] = {0};
    if (s_touch_dev == NULL ||
        touch_read_register(s_touch_dev, TOUCH_REG_TD_STATUS, frame, sizeof(frame)) != ESP_OK) {
        data->state = LV_INDEV_STATE_REL;
        return;
    }

    const uint8_t points = frame[0] & 0x0F;
    if (points == 0 || points > 2) {
        data->state = LV_INDEV_STATE_REL;
        return;
    }

    const uint16_t raw_x = ((uint16_t)(frame[1] & 0x0F) << 8) | frame[2];
    const uint16_t raw_y = ((uint16_t)(frame[3] & 0x0F) << 8) | frame[4];

    /*
     * LCKFB's documented panel transform is swap_xy=true, mirror_x=true,
     * mirror_y=false, with logical geometry 320x240. Apply that transform
     * here to raw FT6336 coordinates. Verify the orientation on the actual PCB.
     */
    uint16_t x = raw_y;
    uint16_t y = raw_x;
    x = (x < TOUCH_X_MAX) ? (TOUCH_X_MAX - 1U - x) : 0U;
    if (y >= TOUCH_Y_MAX) y = TOUCH_Y_MAX - 1U;

    data->point.x = (lv_coord_t)x;
    data->point.y = (lv_coord_t)y;
    data->state = LV_INDEV_STATE_PR;
}

esp_err_t board_touch_ft6336_lvgl_init(lv_disp_t *display)
{
    if (display == NULL) return ESP_ERR_INVALID_ARG;
    if (s_lvgl_indev != NULL) return ESP_OK;

    esp_err_t err = touch_bus_open(&s_touch_bus, &s_touch_dev);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Touch input not enabled; I2C init failed: %s", esp_err_to_name(err));
        return err;
    }
    err = i2c_master_probe(s_touch_bus, TOUCH_I2C_ADDR, 100);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Touch input not enabled; no ACK at 0x38");
        i2c_master_bus_rm_device(s_touch_dev);
        i2c_del_master_bus(s_touch_bus);
        s_touch_dev = NULL;
        s_touch_bus = NULL;
        return err;
    }

    lv_indev_drv_init(&s_lvgl_indev_drv);
    s_lvgl_indev_drv.type = LV_INDEV_TYPE_POINTER;
    s_lvgl_indev_drv.read_cb = ft6336_lvgl_read;
    s_lvgl_indev = lv_indev_drv_register(&s_lvgl_indev_drv);
    if (s_lvgl_indev == NULL) {
        i2c_master_bus_rm_device(s_touch_dev);
        i2c_del_master_bus(s_touch_bus);
        s_touch_dev = NULL;
        s_touch_bus = NULL;
        return ESP_FAIL;
    }
    lv_indev_set_disp(s_lvgl_indev, display);
    ESP_LOGI(TAG, "FT6336 registered as read-only LVGL pointer input (one contact used)");
    return ESP_OK;
}
