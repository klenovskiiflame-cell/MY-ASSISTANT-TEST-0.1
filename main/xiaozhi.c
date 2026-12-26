#include "xiaozhi.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>

#include "esp_log.h"
#include "esp_event.h"
#include "esp_timer.h"
#include "esp_netif_sntp.h"
#include "esp_xiaozhi_chat.h"
#include "esp_xiaozhi_info.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "network.h"
#include "audio_stream.h"
#include "app_ui.h"
#include "camera.h"
#include "esp_heap_caps.h"
#include "esp_mcp_engine.h"
#include "esp_mcp_tool.h"
#include "esp_mcp_property.h"
#include "esp_mcp_data.h"
#include "esp_xiaozhi_camera.h"

static const char *TAG = "XIAOZHI";
static esp_xiaozhi_chat_handle_t s_chat;
static atomic_bool s_ready;
static atomic_bool s_talk_requested;
static atomic_bool s_channel_task_busy;
static atomic_bool s_tts_active;
static esp_xiaozhi_camera_handle_t *s_camera_explain;

static void set_status(const char *status)
{
    ESP_LOGI(TAG, "%s", status);
    app_ui_set_ai_status(status);
}

static esp_mcp_value_t camera_take_photo_callback(const esp_mcp_property_list_t *properties)
{
    const char *question = esp_mcp_property_list_get_property_string(properties, "question");
    if (question == NULL || question[0] == '\0') question = "What is in front of me?";
    if (s_chat == 0) return esp_mcp_value_create_bool(false);

    char vision_url[512] = {0};
    char vision_token[512] = {0};
    esp_err_t err = esp_xiaozhi_chat_get_request_vision(
        s_chat, NULL, vision_url, sizeof(vision_url), vision_token, sizeof(vision_token));
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Xiaozhi vision endpoint unavailable: %s", esp_err_to_name(err));
        app_ui_set_ai_status("VISION SERVICE NOT CONFIGURED");
        return esp_mcp_value_create_bool(false);
    }

    if (s_camera_explain == NULL) {
        const esp_xiaozhi_camera_config_t camera_config = {
            .explain_url = vision_url,
            .explain_token = vision_token[0] != '\0' ? vision_token : NULL,
        };
        err = esp_xiaozhi_camera_create(&camera_config, &s_camera_explain);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Could not create Xiaozhi vision client: %s", esp_err_to_name(err));
            return esp_mcp_value_create_bool(false);
        }
    } else {
        err = esp_xiaozhi_camera_set_explain_url(
            s_camera_explain, vision_url, vision_token[0] != '\0' ? vision_token : NULL);
        if (err != ESP_OK) return esp_mcp_value_create_bool(false);
    }

    app_ui_set_ai_status("CAMERA CAPTURING");
    uint8_t *jpeg_data = NULL;
    size_t jpeg_len = 0;
    err = board_camera_capture_jpeg(&jpeg_data, &jpeg_len);
    if (err != ESP_OK || jpeg_data == NULL || jpeg_len == 0) {
        ESP_LOGE(TAG, "Camera capture for vision failed: %s", esp_err_to_name(err));
        app_ui_set_ai_status("CAMERA CAPTURE FAILED");
        board_camera_free_jpeg(jpeg_data);
        return esp_mcp_value_create_bool(false);
    }

    const esp_xiaozhi_camera_frame_t frame = {
        .data = jpeg_data,
        .len = jpeg_len,
    };
    char *response = (char *)heap_caps_calloc(1, 4096, MALLOC_CAP_8BIT);
    if (response == NULL) {
        board_camera_free_jpeg(jpeg_data);
        return esp_mcp_value_create_bool(false);
    }

    size_t response_len = 0;
    app_ui_set_ai_status("UPLOADING PHOTO");
    err = esp_xiaozhi_camera_explain(
        s_camera_explain, &frame, question, response, 4096, &response_len);
    board_camera_free_jpeg(jpeg_data);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Xiaozhi vision request failed: %s", esp_err_to_name(err));
        app_ui_set_ai_status("VISION REQUEST FAILED");
        free(response);
        return esp_mcp_value_create_bool(false);
    }

    response[response_len < 4096 ? response_len : 4095] = '\0';
    esp_mcp_value_t result = esp_mcp_value_create_string(response);
    free(response);
    app_ui_set_ai_status("VISION RESPONSE RECEIVED");
    return result;
}

static void xiaozhi_audio_callback(const uint8_t *data, int len, void *ctx)
{
    (void)ctx;
    if (data != NULL && len > 0) {
        board_audio_stream_enqueue_opus(data, (size_t)len);
    }
}

static void xiaozhi_event_callback(esp_xiaozhi_chat_event_t event, void *event_data, void *ctx)
{
    (void)ctx;
    switch (event) {
    case ESP_XIAOZHI_CHAT_EVENT_CHAT_TTS_STATE: {
        const esp_xiaozhi_chat_tts_state_t *tts = (const esp_xiaozhi_chat_tts_state_t *)event_data;
        if (tts == NULL) break;
        if (tts->state == ESP_XIAOZHI_CHAT_TTS_STATE_START) {
            atomic_store(&s_tts_active, true);
            board_audio_stream_stop_capture();
            board_audio_stream_set_speaker_enabled(true);
            set_status("XIAOZHI SPEAKING");
        } else if (tts->state == ESP_XIAOZHI_CHAT_TTS_STATE_STOP) {
            atomic_store(&s_tts_active, false);
            board_audio_stream_set_speaker_enabled(false);
            set_status("XIAOZHI READY");
        }
        break;
    }
    case ESP_XIAOZHI_CHAT_EVENT_CHAT_TEXT: {
        const esp_xiaozhi_chat_text_data_t *text = (const esp_xiaozhi_chat_text_data_t *)event_data;
        if (text != NULL && text->text != NULL) {
            ESP_LOGI(TAG, "%s: %s",
                     text->role == ESP_XIAOZHI_CHAT_TEXT_ROLE_USER ? "USER" : "ASSISTANT",
                     text->text);
            app_ui_set_ai_status(text->role == ESP_XIAOZHI_CHAT_TEXT_ROLE_USER ?
                                 "XIAOZHI HEARD YOU" : "XIAOZHI ANSWER RECEIVED");
        }
        break;
    }
    case ESP_XIAOZHI_CHAT_EVENT_CHAT_EMOJI:
        ESP_LOGI(TAG, "Assistant emotion: %s", event_data ? (const char *)event_data : "unknown");
        break;
    case ESP_XIAOZHI_CHAT_EVENT_CHAT_ERROR: {
        const esp_xiaozhi_chat_error_info_t *info = (const esp_xiaozhi_chat_error_info_t *)event_data;
        ESP_LOGE(TAG, "Chat error: %s (%s)",
                 info ? esp_err_to_name(info->code) : "unknown",
                 (info && info->source) ? info->source : "no source");
        atomic_store(&s_ready, false);
        atomic_store(&s_tts_active, false);
        board_audio_stream_stop_capture();
        board_audio_stream_set_speaker_enabled(false);
        set_status("XIAOZHI CONNECTION ERROR");
        break;
    }
    case ESP_XIAOZHI_CHAT_EVENT_CHAT_SYSTEM_CMD:
        if (event_data != NULL && strcmp((const char *)event_data, "reboot") == 0) {
            ESP_LOGW(TAG, "Ignoring remote reboot command; local confirmation is required");
            set_status("REMOTE REBOOT BLOCKED");
        }
        break;
    default:
        break;
    }
}

static void xiaozhi_system_event(void *arg, esp_event_base_t event_base,
                                 int32_t event_id, void *event_data)
{
    (void)arg;
    (void)event_base;
    (void)event_data;
    switch (event_id) {
    case ESP_XIAOZHI_CHAT_EVENT_CONNECTED:
        atomic_store(&s_ready, true);
        set_status("XIAOZHI CLOUD CONNECTED");
        break;
    case ESP_XIAOZHI_CHAT_EVENT_DISCONNECTED:
        atomic_store(&s_ready, false);
        atomic_store(&s_tts_active, false);
        board_audio_stream_stop_capture();
        board_audio_stream_set_speaker_enabled(false);
        set_status("XIAOZHI CLOUD OFFLINE");
        break;
    case ESP_XIAOZHI_CHAT_EVENT_AUDIO_CHANNEL_OPENED: {
        esp_xiaozhi_chat_audio_t params = {0};
        if (esp_xiaozhi_chat_get_audio_params(s_chat, &params) == ESP_OK) {
            board_audio_stream_set_decoder_params(params.sample_rate, params.frame_duration);
        }
        set_status("XIAOZHI AUDIO OPEN");
        break;
    }
    case ESP_XIAOZHI_CHAT_EVENT_AUDIO_CHANNEL_CLOSED:
        atomic_store(&s_tts_active, false);
        board_audio_stream_stop_capture();
        board_audio_stream_set_speaker_enabled(false);
        set_status("XIAOZHI READY");
        break;
    case ESP_XIAOZHI_CHAT_EVENT_SERVER_GOODBYE:
        set_status("XIAOZHI SERVER CLOSED SESSION");
        break;
    default:
        break;
    }
}

static void audio_channel_task(void *arg)
{
    (void)arg;
    esp_err_t err = ESP_OK;
    bool opened_here = false;

    if (!atomic_load(&s_ready) || s_chat == 0) {
        set_status("XIAOZHI NOT READY");
        goto done;
    }
    if (!esp_xiaozhi_chat_is_audio_channel_opened(s_chat)) {
        set_status("XIAOZHI CONNECTING AUDIO");
        err = esp_xiaozhi_chat_open_audio_channel(s_chat, NULL, NULL, 0);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Open audio channel failed: %s", esp_err_to_name(err));
            set_status("XIAOZHI AUDIO CONNECT FAILED");
            goto done;
        }
        opened_here = true;
        esp_xiaozhi_chat_audio_t params = {0};
        if (esp_xiaozhi_chat_get_audio_params(s_chat, &params) == ESP_OK) {
            board_audio_stream_set_decoder_params(params.sample_rate, params.frame_duration);
        }
    }

    if (!atomic_load(&s_talk_requested)) {
        if (opened_here) esp_xiaozhi_chat_close_audio_channel(s_chat);
        goto done;
    }

    err = esp_xiaozhi_chat_send_start_listening(
        s_chat, ESP_XIAOZHI_CHAT_LISTENING_MODE_MANUAL);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Start listening failed: %s", esp_err_to_name(err));
        set_status("XIAOZHI LISTEN START FAILED");
        if (opened_here) esp_xiaozhi_chat_close_audio_channel(s_chat);
        goto done;
    }
    if (atomic_load(&s_talk_requested)) {
        board_audio_stream_start_capture();
        set_status("XIAOZHI LISTENING");
        /* Release may race with audio-channel setup; re-check after capture starts. */
        if (!atomic_load(&s_talk_requested)) {
            board_audio_stream_stop_capture();
            esp_xiaozhi_chat_send_stop_listening(s_chat);
            set_status("XIAOZHI READY");
        }
    } else {
        esp_xiaozhi_chat_send_stop_listening(s_chat);
        set_status("XIAOZHI READY");
    }

done:
    atomic_store(&s_channel_task_busy, false);
    vTaskDelete(NULL);
}

static void xiaozhi_bootstrap_task(void *arg)
{
    (void)arg;
    set_status("WAITING FOR WI-FI");
    while (!board_network_is_connected()) {
        set_status("XIAOZHI WAITING FOR WI-FI");
        vTaskDelay(pdMS_TO_TICKS(1000));
    }

    set_status("SYNCING CLOCK");
    const esp_sntp_config_t sntp_cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    esp_err_t time_err = esp_netif_sntp_init(&sntp_cfg);
    if (time_err == ESP_OK) {
        time_err = esp_netif_sntp_sync_wait(pdMS_TO_TICKS(15000));
        if (time_err != ESP_OK) ESP_LOGW(TAG, "NTP sync did not complete: %s", esp_err_to_name(time_err));
        esp_netif_sntp_deinit();
    } else {
        ESP_LOGW(TAG, "Could not start SNTP: %s", esp_err_to_name(time_err));
    }

    set_status("XIAOZHI SERVER DISCOVERY");
    esp_xiaozhi_chat_info_t info = {0};
    esp_err_t err = esp_xiaozhi_chat_get_info(&info);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Xiaozhi bootstrap failed: %s", esp_err_to_name(err));
        set_status("XIAOZHI SERVER DISCOVERY FAILED");
        esp_xiaozhi_chat_free_info(&info);
        vTaskDelete(NULL);
        return;
    }

    if (info.has_activation_challenge && info.has_serial_number) {
        ESP_LOGE(TAG, "Server requires a serial-number HMAC signing key; this board has no configured secure signing provider");
        set_status("XIAOZHI ACTIVATION NEEDS DEVICE KEY");
        esp_xiaozhi_chat_free_info(&info);
        vTaskDelete(NULL);
        return;
    }

    if (info.has_activation_code || info.has_activation_challenge) {
        if (info.has_activation_code) {
            char status[96];
            snprintf(status, sizeof(status), "ACTIVATE XIAOZHI CODE: %s",
                     info.activation_code ? info.activation_code : "CHECK LCD");
            set_status(status);
            ESP_LOGI(TAG, "Enter the displayed activation code in the Xiaozhi account portal.");
        } else {
            set_status("XIAOZHI WAITING FOR ACTIVATION");
        }

        const int timeout_ms = info.activation_timeout_ms > 0 ? info.activation_timeout_ms : 600000;
        const int64_t deadline = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
        bool activated = false;
        while (esp_timer_get_time() < deadline && board_network_is_connected()) {
            if (info.has_activation_challenge) {
                err = esp_xiaozhi_chat_activate(&info, NULL);
                if (err == ESP_OK) {
                    activated = true;
                    break;
                }
                if (err != ESP_ERR_TIMEOUT) {
                    ESP_LOGE(TAG, "Xiaozhi challenge activation failed: %s", esp_err_to_name(err));
                    break;
                }
            }

            vTaskDelay(pdMS_TO_TICKS(3000));
            esp_xiaozhi_chat_free_info(&info);
            memset(&info, 0, sizeof(info));
            err = esp_xiaozhi_chat_get_info(&info);
            if (err == ESP_OK && !info.has_activation_code && !info.has_activation_challenge) {
                activated = true;
                break;
            }
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "Xiaozhi activation polling failed: %s", esp_err_to_name(err));
                esp_xiaozhi_chat_free_info(&info);
                memset(&info, 0, sizeof(info));
            }
        }

        if (!activated) {
            set_status("XIAOZHI ACTIVATION TIMED OUT");
            esp_xiaozhi_chat_free_info(&info);
            vTaskDelete(NULL);
            return;
        }
        if (info.has_activation_code || info.has_activation_challenge) {
            esp_xiaozhi_chat_free_info(&info);
            memset(&info, 0, sizeof(info));
            err = esp_xiaozhi_chat_get_info(&info);
            if (err != ESP_OK) {
                set_status("XIAOZHI CONFIG REFRESH FAILED");
                esp_xiaozhi_chat_free_info(&info);
                vTaskDelete(NULL);
                return;
            }
        }
    }

    esp_mcp_t *mcp = NULL;
    esp_err_t mcp_err = esp_mcp_create(&mcp);
    if (mcp_err == ESP_OK && mcp != NULL) {
        esp_mcp_tool_t *camera_tool = esp_mcp_tool_create(
            "self.camera.take_photo",
            "Take and upload a photo only when the user explicitly asks what the camera sees; return a natural-language description.",
            camera_take_photo_callback);
        if (camera_tool != NULL) {
            esp_mcp_property_t *question_property = esp_mcp_property_create_with_string(
                "question", "Describe the scene and important objects.");
            if (question_property != NULL) esp_mcp_tool_add_property(camera_tool, question_property);
            esp_mcp_add_tool(mcp, camera_tool);
        } else {
            ESP_LOGW(TAG, "Could not register camera vision MCP tool");
        }
    } else {
        ESP_LOGW(TAG, "MCP engine unavailable; starting Xiaozhi without camera vision tool");
        mcp = NULL;
    }

    esp_xiaozhi_chat_config_t config = ESP_XIAOZHI_CHAT_DEFAULT_CONFIG();
    config.audio_type = ESP_XIAOZHI_CHAT_AUDIO_TYPE_OPUS;
    config.audio_callback = xiaozhi_audio_callback;
    config.event_callback = xiaozhi_event_callback;
    config.mcp_engine = mcp;
    config.owns_mcp_engine = (mcp != NULL);
    config.has_mqtt_config = info.has_mqtt_config;
    config.has_websocket_config = info.has_websocket_config;

    err = esp_xiaozhi_chat_init(&config, &s_chat);
    if (err == ESP_OK) {
        board_audio_stream_set_chat_handle(s_chat);
        err = esp_event_handler_register(ESP_XIAOZHI_CHAT_EVENTS, ESP_EVENT_ANY_ID,
                                         xiaozhi_system_event, NULL);
    }
    if (err == ESP_OK) err = esp_xiaozhi_chat_start(s_chat);
    esp_xiaozhi_chat_free_info(&info);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Xiaozhi chat start failed: %s", esp_err_to_name(err));
        set_status("XIAOZHI START FAILED");
        if (s_chat != 0) {
            esp_xiaozhi_chat_deinit(s_chat);
            s_chat = 0;
        }
        vTaskDelete(NULL);
        return;
    }

    set_status("XIAOZHI CONNECTING");
    vTaskDelete(NULL);
}

esp_err_t board_xiaozhi_init(void)
{
    if (xTaskCreate(xiaozhi_bootstrap_task, "xiaozhi_bootstrap", 8192, NULL, 5, NULL) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void board_xiaozhi_start_listening(void)
{
    if (!atomic_load(&s_ready)) {
        set_status("XIAOZHI NOT CONNECTED");
        return;
    }
    atomic_store(&s_talk_requested, true);
    bool expected = false;
    if (atomic_compare_exchange_strong(&s_channel_task_busy, &expected, true)) {
        if (xTaskCreate(audio_channel_task, "xiaozhi_channel", 4096, NULL, 6, NULL) != pdPASS) {
            atomic_store(&s_channel_task_busy, false);
            set_status("XIAOZHI TASK ERROR");
        }
    } else if (esp_xiaozhi_chat_is_audio_channel_opened(s_chat)) {
        esp_xiaozhi_chat_send_start_listening(s_chat, ESP_XIAOZHI_CHAT_LISTENING_MODE_MANUAL);
        board_audio_stream_start_capture();
    }
}

void board_xiaozhi_stop_listening(void)
{
    atomic_store(&s_talk_requested, false);
    board_audio_stream_stop_capture();
    if (s_chat != 0 && esp_xiaozhi_chat_is_audio_channel_opened(s_chat)) {
        esp_xiaozhi_chat_send_stop_listening(s_chat);
    }
}

bool board_xiaozhi_is_ready(void)
{
    return atomic_load(&s_ready);
}

bool board_xiaozhi_is_audio_active(void)
{
    return atomic_load(&s_talk_requested) || atomic_load(&s_tts_active);
}
