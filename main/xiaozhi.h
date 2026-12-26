#pragma once
#include <stdbool.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
esp_err_t board_xiaozhi_init(void);
void board_xiaozhi_start_listening(void);
void board_xiaozhi_stop_listening(void);
bool board_xiaozhi_is_ready(void);
bool board_xiaozhi_is_audio_active(void);
#ifdef __cplusplus
}
#endif
