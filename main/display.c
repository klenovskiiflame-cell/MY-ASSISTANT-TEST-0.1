#include <stdint.h>
#include <stdlib.h>
#include "display.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/spi_master.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "BOARD_DISPLAY";
#define PCA9557_ADDR 0x19
#define PCA9557_REG_OUTPUT 0x01
#define PCA9557_REG_CONFIG 0x03
#define LCD_WIDTH 320
#define LCD_HEIGHT 240
#define LCD_LINES_PER_CHUNK 20

static esp_lcd_panel_handle_t s_panel;
static esp_lcd_panel_io_handle_t s_panel_io;
static SemaphoreHandle_t s_color_done;

static bool lcd_color_transfer_done(esp_lcd_panel_io_handle_t panel_io,
                                     esp_lcd_panel_io_event_data_t *edata,
                                     void *user_ctx)
{
    (void)panel_io;
    (void)edata;
    BaseType_t high_task_woken = pdFALSE;
    xSemaphoreGiveFromISR((SemaphoreHandle_t)user_ctx, &high_task_woken);
    return high_task_woken == pdTRUE;
}

static esp_err_t pca9557_write(i2c_master_dev_handle_t dev, uint8_t reg, uint8_t value)
{
    const uint8_t payload[] = {reg, value};
    return i2c_master_transmit(dev, payload, sizeof(payload), 1000);
}

static esp_err_t board_expander_prepare(void)
{
    i2c_master_bus_handle_t bus = NULL;
    i2c_master_dev_handle_t dev = NULL;
    const i2c_master_bus_config_t bus_config = {
        .i2c_port = I2C_NUM_0, .sda_io_num = GPIO_NUM_1, .scl_io_num = GPIO_NUM_2,
        .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t err = i2c_new_master_bus(&bus_config, &bus);
    if (err != ESP_OK) return err;
    const i2c_device_config_t dev_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = PCA9557_ADDR, .scl_speed_hz = 100000,
    };
    err = i2c_master_bus_add_device(bus, &dev_config, &dev);
    if (err == ESP_OK) err = pca9557_write(dev, PCA9557_REG_OUTPUT, 0x05);
    if (err == ESP_OK) err = pca9557_write(dev, PCA9557_REG_CONFIG, 0xF8);
    /* Select LCD (IO0 low); keep amplifier PA_EN (IO1) low. */
    if (err == ESP_OK) err = pca9557_write(dev, PCA9557_REG_OUTPUT, 0x04);
    if (dev != NULL) {
        esp_err_t cleanup = i2c_master_bus_rm_device(dev);
        if (err == ESP_OK) err = cleanup;
    }
    if (bus != NULL) {
        esp_err_t cleanup = i2c_del_master_bus(bus);
        if (err == ESP_OK) err = cleanup;
    }
    return err;
}

esp_err_t board_display_st7789_test(void)
{
    if (s_panel != NULL) return ESP_OK;
    ESP_LOGI(TAG, "Preparing PCA9557 at 0x19; amplifier remains disabled");
    esp_err_t err = board_expander_prepare();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "PCA9557 setup failed: %s", esp_err_to_name(err));
        return err;
    }
    const gpio_config_t backlight_config = {
        .pin_bit_mask = 1ULL << GPIO_NUM_42, .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE, .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    err = gpio_config(&backlight_config);
    if (err != ESP_OK) return err;

    const spi_bus_config_t bus_config = {
        .sclk_io_num = GPIO_NUM_41, .mosi_io_num = GPIO_NUM_40, .miso_io_num = GPIO_NUM_NC,
        .quadwp_io_num = GPIO_NUM_NC, .quadhd_io_num = GPIO_NUM_NC,
        .max_transfer_sz = LCD_WIDTH * LCD_LINES_PER_CHUNK * sizeof(uint16_t),
    };
    err = spi_bus_initialize(SPI3_HOST, &bus_config, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "SPI3 initialization failed: %s", esp_err_to_name(err));
        return err;
    }
    const esp_lcd_panel_io_spi_config_t io_config = {
        .cs_gpio_num = GPIO_NUM_NC, /* LCD CS is held low by PCA9557 IO0 */
        .dc_gpio_num = GPIO_NUM_39, .spi_mode = 2, .pclk_hz = 20000000,
        .trans_queue_depth = 1, .lcd_cmd_bits = 8, .lcd_param_bits = 8,
    };
    err = esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI3_HOST, &io_config, &s_panel_io);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LCD SPI IO creation failed: %s", esp_err_to_name(err));
        spi_bus_free(SPI3_HOST);
        return err;
    }
    s_color_done = xSemaphoreCreateBinary();
    if (s_color_done == NULL) {
        esp_lcd_panel_io_del(s_panel_io);
        s_panel_io = NULL;
        spi_bus_free(SPI3_HOST);
        return ESP_ERR_NO_MEM;
    }
    const esp_lcd_panel_io_callbacks_t callbacks = {
        .on_color_trans_done = lcd_color_transfer_done,
    };
    err = esp_lcd_panel_io_register_event_callbacks(s_panel_io, &callbacks, s_color_done);
    if (err != ESP_OK) {
        vSemaphoreDelete(s_color_done);
        s_color_done = NULL;
        esp_lcd_panel_io_del(s_panel_io);
        s_panel_io = NULL;
        spi_bus_free(SPI3_HOST);
        return err;
    }

    const esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = GPIO_NUM_NC, .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB, .bits_per_pixel = 16,
    };
    err = esp_lcd_new_panel_st7789(s_panel_io, &panel_config, &s_panel);
    if (err == ESP_OK) err = esp_lcd_panel_reset(s_panel);
    if (err == ESP_OK) err = esp_lcd_panel_init(s_panel);
    if (err == ESP_OK) err = esp_lcd_panel_invert_color(s_panel, true);
    if (err == ESP_OK) err = esp_lcd_panel_swap_xy(s_panel, true);
    if (err == ESP_OK) err = esp_lcd_panel_mirror(s_panel, true, false);
    if (err == ESP_OK) err = esp_lcd_panel_disp_on_off(s_panel, true);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ST7789 initialization failed: %s", esp_err_to_name(err));
        if (s_panel != NULL) { esp_lcd_panel_del(s_panel); s_panel = NULL; }
        esp_lcd_panel_io_del(s_panel_io);
        s_panel_io = NULL;
        vSemaphoreDelete(s_color_done);
        s_color_done = NULL;
        spi_bus_free(SPI3_HOST);
        return err;
    }
    /* The board backlight is active-low; enable only after panel initialization. */
    err = gpio_set_level(GPIO_NUM_42, 0);
    if (err != ESP_OK) return err;

    uint16_t *line_buffer = heap_caps_malloc(
        LCD_WIDTH * LCD_LINES_PER_CHUNK * sizeof(uint16_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (line_buffer == NULL) {
        ESP_LOGE(TAG, "Could not allocate DMA line buffer");
        return ESP_ERR_NO_MEM;
    }
    static const uint16_t colors[] = {0x001F, 0x07E0, 0xF800};
    for (size_t band = 0; band < 3 && err == ESP_OK; ++band) {
        for (size_t i = 0; i < LCD_WIDTH * LCD_LINES_PER_CHUNK; ++i) line_buffer[i] = colors[band];
        const int y_start = (int)(band * (LCD_HEIGHT / 3));
        const int y_end = y_start + (LCD_HEIGHT / 3);
        for (int y = y_start; y < y_end && err == ESP_OK; y += LCD_LINES_PER_CHUNK) {
            err = esp_lcd_panel_draw_bitmap(
                s_panel, 0, y, LCD_WIDTH, y + LCD_LINES_PER_CHUNK, line_buffer);
            if (err == ESP_OK && xSemaphoreTake(s_color_done, pdMS_TO_TICKS(1000)) != pdTRUE) {
                err = ESP_ERR_TIMEOUT;
            }
        }
    }
    free(line_buffer);
    if (err == ESP_OK) ESP_LOGI(TAG, "ST7789 initialized; RGB test bands sent (blue/green/red)");
    else ESP_LOGE(TAG, "LCD test pattern transfer failed: %s", esp_err_to_name(err));
    return err;
}

esp_err_t board_display_set_camera_power(bool enabled)
{
    if (s_panel == NULL) return ESP_ERR_INVALID_STATE;
    i2c_master_bus_handle_t bus = NULL;
    i2c_master_dev_handle_t dev = NULL;
    const i2c_master_bus_config_t bus_config = {
        .i2c_port = I2C_NUM_0, .sda_io_num = GPIO_NUM_1, .scl_io_num = GPIO_NUM_2,
        .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t err = i2c_new_master_bus(&bus_config, &bus);
    if (err != ESP_OK) return err;
    const i2c_device_config_t dev_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = PCA9557_ADDR, .scl_speed_hz = 100000,
    };
    err = i2c_master_bus_add_device(bus, &dev_config, &dev);
    /* IO2 is active-high camera PWDN; IO0 keeps LCD selected; IO1 keeps PA disabled. */
    if (err == ESP_OK) err = pca9557_write(dev, PCA9557_REG_OUTPUT, enabled ? 0x00 : 0x04);
    if (dev != NULL) {
        esp_err_t cleanup = i2c_master_bus_rm_device(dev);
        if (err == ESP_OK) err = cleanup;
    }
    if (bus != NULL) {
        esp_err_t cleanup = i2c_del_master_bus(bus);
        if (err == ESP_OK) err = cleanup;
    }
    return err;
}

esp_err_t board_display_get_lvgl_handles(esp_lcd_panel_io_handle_t *io_handle,
                                         esp_lcd_panel_handle_t *panel_handle)
{
    if (io_handle == NULL || panel_handle == NULL) return ESP_ERR_INVALID_ARG;
    if (s_panel == NULL || s_panel_io == NULL) return ESP_ERR_INVALID_STATE;
    *io_handle = s_panel_io;
    *panel_handle = s_panel;
    return ESP_OK;
}
