#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t board_audio_stream_init(void);
void board_audio_stream_set_chat_handle(uint32_t chat_handle);
void board_audio_stream_set_decoder_params(int sample_rate, int frame_duration_ms);
void board_audio_stream_start_capture(void);
void board_audio_stream_stop_capture(void);
void board_audio_stream_set_speaker_enabled(bool enabled);
void board_audio_stream_enqueue_opus(const uint8_t *data, size_t length);

#ifdef __cplusplus
}
#endif
