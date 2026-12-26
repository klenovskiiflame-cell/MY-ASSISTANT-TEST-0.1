#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

esp_err_t board_camera_capture_to_sd(void);
esp_err_t board_camera_capture_jpeg(uint8_t **jpeg_data, size_t *jpeg_len);
void board_camera_free_jpeg(uint8_t *jpeg_data);
