#pragma once
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define STORAGE_SD_MOUNT_POINT "/sdcard"

/** Mount the onboard TF slot using SDMMC 1-bit mode. Never formats the card. */
esp_err_t storage_sd_init(void);
/** Unmount the card before physical removal. */
esp_err_t storage_sd_deinit(void);
bool storage_sd_is_mounted(void);

#ifdef __cplusplus
}
#endif
