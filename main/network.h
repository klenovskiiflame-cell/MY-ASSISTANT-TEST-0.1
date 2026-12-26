#pragma once
#include <stdbool.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Starts station mode or secure BLE provisioning; never erases NVS automatically. */
esp_err_t board_network_init(void);
bool board_network_is_connected(void);
bool board_network_is_provisioning(void);
const char *board_network_get_service_name(void);
const char *board_network_get_pop(void);
#ifdef __cplusplus
}
#endif
