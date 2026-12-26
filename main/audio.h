#pragma once
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Records five seconds from ES7210 MIC1+MIC2 and saves a WAV file on mounted SD. */
esp_err_t board_audio_record_five_seconds(void);
/* Plays a short, low-level tone through ES8311; PA_EN is enabled only during the test. */
esp_err_t board_audio_speaker_test(void);
#ifdef __cplusplus
}
#endif
