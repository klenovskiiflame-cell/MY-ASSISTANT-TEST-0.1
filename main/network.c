#include "network.h"

#include <stdio.h>
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "wifi_provisioning/manager.h"
#include "wifi_provisioning/scheme_ble.h"

static const char *TAG = "BOARD_NETWORK";
static bool s_initialized;
static bool s_provisioning;
static volatile bool s_connected;
static char s_service_name[13];
static char s_pop[9];

static void network_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT) {
        if (id == WIFI_EVENT_STA_START) {
            if (!s_provisioning) esp_wifi_connect();
        } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
            s_connected = false;
            if (!s_provisioning) {
                ESP_LOGW(TAG, "Wi-Fi disconnected; retrying");
                esp_wifi_connect();
            }
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *event = (const ip_event_got_ip_t *)data;
        s_connected = true;
        ESP_LOGI(TAG, "Wi-Fi connected; IP=" IPSTR, IP2STR(&event->ip_info.ip));
    } else if (base == WIFI_PROV_EVENT) {
        switch (id) {
        case WIFI_PROV_START:
            ESP_LOGI(TAG, "BLE Wi-Fi provisioning started; service=%s", s_service_name);
            break;
        case WIFI_PROV_CRED_RECV: {
            const wifi_sta_config_t *cfg = (const wifi_sta_config_t *)data;
            ESP_LOGI(TAG, "Wi-Fi credentials received for SSID: %s", (const char *)cfg->ssid);
            break;
        }
        case WIFI_PROV_CRED_FAIL:
            ESP_LOGE(TAG, "Wi-Fi provisioning failed; check AP availability and password");
            break;
        case WIFI_PROV_CRED_SUCCESS:
            ESP_LOGI(TAG, "Wi-Fi credentials accepted");
            break;
        case WIFI_PROV_END:
            ESP_LOGI(TAG, "BLE provisioning finished");
            wifi_prov_mgr_deinit();
            s_provisioning = false;
            break;
        default:
            break;
        }
    }
}

static void make_provisioning_credentials(void)
{
    static const char alphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(s_service_name, sizeof(s_service_name), "MYA-%02X%02X%02X", mac[3], mac[4], mac[5]);
    for (size_t i = 0; i < 8; ++i) {
        s_pop[i] = alphabet[esp_random() % (sizeof(alphabet) - 1)];
    }
    s_pop[8] = '\0';
}

esp_err_t board_network_init(void)
{
    if (s_initialized) return ESP_OK;

    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS init failed (%s); refusing to erase NVS automatically", esp_err_to_name(err));
        return err;
    }
    err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;

    if (esp_netif_create_default_wifi_sta() == NULL) return ESP_FAIL;
    const wifi_init_config_t wifi_cfg = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&wifi_cfg);
    if (err != ESP_OK) return err;

    err = esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, network_event_handler, NULL);
    if (err != ESP_OK) return err;
    err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, network_event_handler, NULL);
    if (err != ESP_OK) return err;
    err = esp_event_handler_register(WIFI_PROV_EVENT, ESP_EVENT_ANY_ID, network_event_handler, NULL);
    if (err != ESP_OK) return err;

    wifi_prov_mgr_config_t prov_cfg = {
        .scheme = wifi_prov_scheme_ble,
        .scheme_event_handler = WIFI_PROV_SCHEME_BLE_EVENT_HANDLER_FREE_BTDM,
    };
    err = wifi_prov_mgr_init(prov_cfg);
    if (err != ESP_OK) return err;

    bool provisioned = false;
    err = wifi_prov_mgr_is_provisioned(&provisioned);
    if (err != ESP_OK) {
        wifi_prov_mgr_deinit();
        return err;
    }

    if (provisioned) {
        ESP_LOGI(TAG, "Wi-Fi credentials already stored; starting station mode");
        wifi_prov_mgr_deinit();
        err = esp_wifi_set_mode(WIFI_MODE_STA);
        if (err == ESP_OK) err = esp_wifi_start();
        if (err != ESP_OK) return err;
    } else {
        make_provisioning_credentials();
        s_provisioning = true;
        ESP_LOGI(TAG, "First boot: secure BLE provisioning; device=%s, proof-of-possession=%s",
                 s_service_name, s_pop);

        const char *pop = s_pop;
        wifi_prov_security1_params_t *sec_params = (wifi_prov_security1_params_t *)pop;
        err = wifi_prov_mgr_start_provisioning(WIFI_PROV_SECURITY_1,
                                                (const void *)sec_params,
                                                s_service_name, NULL);
        if (err != ESP_OK) {
            s_provisioning = false;
            wifi_prov_mgr_deinit();
            return err;
        }
    }

    s_initialized = true;
    return ESP_OK;
}

bool board_network_is_connected(void)
{
    return s_connected;
}

bool board_network_is_provisioning(void)
{
    return s_provisioning;
}

const char *board_network_get_service_name(void)
{
    return s_service_name;
}

const char *board_network_get_pop(void)
{
    return s_pop;
}
