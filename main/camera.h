#pragma once
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Captures one GC0308 frame on explicit request and atomically saves JPEG to SD. */
esp_err_t board_camera_capture_to_sd(void);
#ifdef __cplusplus
}
#endif
