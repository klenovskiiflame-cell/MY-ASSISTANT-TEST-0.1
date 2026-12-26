#pragma once

#include "esp_err.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"

esp_err_t board_display_st7789_test(void);
esp_err_t board_display_set_camera_power(bool enabled);
esp_err_t board_display_get_lvgl_handles(esp_lcd_panel_io_handle_t *io_handle,
                                         esp_lcd_panel_handle_t *panel_handle);
