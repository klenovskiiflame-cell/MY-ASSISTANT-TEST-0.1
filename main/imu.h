#pragma once
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Initializes QMI8658 using the LCKFB reference settings and logs one sample. */
esp_err_t board_imu_qmi8658_diagnostics(void);
#ifdef __cplusplus
}
#endif
