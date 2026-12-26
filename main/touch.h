#pragma once

#include "esp_err.h"
#include "lvgl.h"

esp_err_t board_touch_ft6336_diagnostics(void);
esp_err_t board_touch_ft6336_lvgl_init(lv_disp_t *display);
