#include "app_ui.h"
#include <stdbool.h>

#include "display.h"
#include "touch.h"
#include "camera.h"
#include "audio.h"
#include "network.h"
#include "xiaozhi.h"
#include <stdint.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "lvgl.h"

#define UI_LCD_H_RES 320
#define UI_LCD_V_RES 240
#define UI_DRAW_BUFFER_LINES 40

static const char *TAG = "APP_UI";
static lv_disp_t *s_display;
static lv_obj_t *s_touch_feedback;
static lv_obj_t *s_status_label;
static char s_ai_status[96] = "starting";

static void network_status_timer(lv_timer_t *timer)
{
    (void)timer;
    if (s_status_label == NULL) return;
    char status[256];
    if (board_network_is_connected()) {
        snprintf(status, sizeof(status), "DISPLAY   ST7789 / LVGL\nTOUCH      FT6336 input\nNETWORK  connected\nAI             %s\nSD             mounted / see UART", s_ai_status);
    } else if (board_network_is_provisioning()) {
        snprintf(status, sizeof(status), "DISPLAY   ST7789 / LVGL\nTOUCH      FT6336 input\nNETWORK  secure BLE setup\nDEVICE    %s\nPAIR CODE %s\nAI             %s", board_network_get_service_name(), board_network_get_pop(), s_ai_status);
    } else {
        snprintf(status, sizeof(status), "DISPLAY   ST7789 / LVGL\nTOUCH      FT6336 input\nNETWORK  connecting / unavailable\nAI             %s\nSD             mounted / see UART", s_ai_status);
    }
    lv_label_set_text(s_status_label, status);
}

static lv_obj_t *s_camera_feedback;
static bool s_hardware_action_busy;

static void hardware_action_task(void *arg)
{
    const uintptr_t action = (uintptr_t)arg;
    esp_err_t err = action == 1U ? board_audio_record_five_seconds() :
                    (action == 2U ? board_audio_speaker_test() : board_camera_capture_to_sd());
    if (lvgl_port_lock(10000)) {
        if (s_camera_feedback != NULL) {
            if (action == 1U) {
                lv_label_set_text(s_camera_feedback, err == ESP_OK ? "WAV SAVED TO SD" : "MIC / SD ERROR");
            } else if (action == 2U) {
                lv_label_set_text(s_camera_feedback, err == ESP_OK ? "SPEAKER TEST OK" : "ES8311 / PA ERROR");
            } else {
                lv_label_set_text(s_camera_feedback, err == ESP_OK ? "PHOTO SAVED TO SD" : "CAMERA / SD ERROR");
            }
        }
        s_hardware_action_busy = false;
        lvgl_port_unlock();
    } else {
        s_hardware_action_busy = false;
    }
    vTaskDelete(NULL);
}

static void start_hardware_action(uintptr_t action)
{
    if (board_xiaozhi_is_audio_active()) {
        if (s_camera_feedback != NULL) lv_label_set_text(s_camera_feedback, "XIAOZHI AUDIO BUSY");
        return;
    }
    if (s_hardware_action_busy) return;
    s_hardware_action_busy = true;
    if (s_camera_feedback != NULL) {
        lv_label_set_text(s_camera_feedback, action == 1U ? "RECORDING 5 SECONDS..." :
                          (action == 2U ? "SPEAKER TEST..." : "CAPTURING PHOTO..."));
    }
    if (xTaskCreate(hardware_action_task, "board_media_action", 12288,
                    (void *)action, 5, NULL) != pdPASS) {
        s_hardware_action_busy = false;
        if (s_camera_feedback != NULL) lv_label_set_text(s_camera_feedback, "TASK START FAILED");
    }
}

static void camera_button_event(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED) start_hardware_action(0U);
}

static void record_button_event(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED) start_hardware_action(1U);
}

static void speaker_button_event(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED) start_hardware_action(2U);
}

static void talk_button_event(lv_event_t *event)
{
    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_PRESSED) {
        board_xiaozhi_start_listening();
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        board_xiaozhi_stop_listening();
    }
}

static void touch_test_button_event(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_CLICKED && s_touch_feedback != NULL) {
        lv_label_set_text(s_touch_feedback, "TOUCH INPUT: WORKING");
    }
}

esp_err_t app_ui_init(void)
{
    if (s_display != NULL) return ESP_OK;

    esp_lcd_panel_io_handle_t io_handle = NULL;
    esp_lcd_panel_handle_t panel_handle = NULL;
    esp_err_t err = board_display_get_lvgl_handles(&io_handle, &panel_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Display handles are not ready: %s", esp_err_to_name(err));
        return err;
    }

    const lvgl_port_cfg_t lvgl_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    err = lvgl_port_init(&lvgl_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LVGL port init failed: %s", esp_err_to_name(err));
        return err;
    }

    const lvgl_port_display_cfg_t display_cfg = {
        .io_handle = io_handle,
        .panel_handle = panel_handle,
        .buffer_size = UI_LCD_H_RES * UI_DRAW_BUFFER_LINES,
        .double_buffer = true,
        .hres = UI_LCD_H_RES,
        .vres = UI_LCD_V_RES,
        .monochrome = false,
        .rotation = {
            .swap_xy = true,
            .mirror_x = true,
            .mirror_y = false,
        },
        .flags = {
            .buff_dma = false,
            .buff_spiram = true,
        },
    };
    s_display = lvgl_port_add_disp(&display_cfg);
    if (s_display == NULL) {
        ESP_LOGE(TAG, "LVGL display registration failed");
        return ESP_FAIL;
    }

    if (!lvgl_port_lock(0)) {
        ESP_LOGE(TAG, "Could not acquire LVGL lock");
        return ESP_ERR_TIMEOUT;
    }

    lv_obj_t *screen = lv_disp_get_scr_act(s_display);
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x101827), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, LV_PART_MAIN);

    lv_obj_t *title = lv_label_create(screen);
    lv_label_set_text(title, "MY ASSISTANT");
    lv_obj_set_style_text_color(title, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 18);

    lv_obj_t *subtitle = lv_label_create(screen);
    lv_label_set_text(subtitle, "ESP32-S3  |  SYSTEM");
    lv_obj_set_style_text_color(subtitle, lv_color_hex(0x63D6C5), LV_PART_MAIN);
    lv_obj_align(subtitle, LV_ALIGN_TOP_MID, 0, 46);

    s_status_label = lv_label_create(screen);
    lv_obj_set_style_text_color(s_status_label, lv_color_hex(0xE5E7EB), LV_PART_MAIN);
    lv_obj_align(s_status_label, LV_ALIGN_CENTER, 0, -18);
    network_status_timer(NULL);
    lv_timer_create(network_status_timer, 1000, NULL);

    s_touch_feedback = lv_label_create(screen);
    lv_label_set_text(s_touch_feedback, "TOUCH INPUT: WAITING");
    lv_obj_set_style_text_color(s_touch_feedback, lv_color_hex(0x63D6C5), LV_PART_MAIN);
    lv_obj_align(s_touch_feedback, LV_ALIGN_CENTER, 0, 52);

    lv_obj_t *button = lv_btn_create(screen);
    lv_obj_set_size(button, 170, 38);
    lv_obj_align(button, LV_ALIGN_CENTER, 0, 92);
    lv_obj_add_event_cb(button, touch_test_button_event, LV_EVENT_CLICKED, NULL);
    lv_obj_t *button_label = lv_label_create(button);
    lv_label_set_text(button_label, "TEST TOUCH");
    lv_obj_center(button_label);

    s_camera_feedback = lv_label_create(screen);
    lv_label_set_text(s_camera_feedback, "CAMERA: STANDBY");
    lv_obj_set_style_text_color(s_camera_feedback, lv_color_hex(0x63D6C5), LV_PART_MAIN);
    lv_obj_align(s_camera_feedback, LV_ALIGN_CENTER, 0, 118);

    lv_obj_t *camera_button = lv_btn_create(screen);
    lv_obj_set_size(camera_button, 72, 34);
    lv_obj_align(camera_button, LV_ALIGN_CENTER, -120, 158);
    lv_obj_add_event_cb(camera_button, camera_button_event, LV_EVENT_CLICKED, NULL);
    lv_obj_t *camera_button_label = lv_label_create(camera_button);
    lv_label_set_text(camera_button_label, "PHOTO");
    lv_obj_center(camera_button_label);

    lv_obj_t *record_button = lv_btn_create(screen);
    lv_obj_set_size(record_button, 72, 34);
    lv_obj_align(record_button, LV_ALIGN_CENTER, -40, 158);
    lv_obj_add_event_cb(record_button, record_button_event, LV_EVENT_CLICKED, NULL);
    lv_obj_t *record_button_label = lv_label_create(record_button);
    lv_label_set_text(record_button_label, "REC 5S");
    lv_obj_center(record_button_label);

    lv_obj_t *speaker_button = lv_btn_create(screen);
    lv_obj_set_size(speaker_button, 72, 34);
    lv_obj_align(speaker_button, LV_ALIGN_CENTER, 40, 158);
    lv_obj_add_event_cb(speaker_button, speaker_button_event, LV_EVENT_CLICKED, NULL);
    lv_obj_t *speaker_button_label = lv_label_create(speaker_button);
    lv_label_set_text(speaker_button_label, "BEEP");
    lv_obj_center(speaker_button_label);

    lv_obj_t *talk_button = lv_btn_create(screen);
    lv_obj_set_size(talk_button, 72, 34);
    lv_obj_align(talk_button, LV_ALIGN_CENTER, 120, 158);
    lv_obj_add_event_cb(talk_button, talk_button_event, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(talk_button, talk_button_event, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(talk_button, talk_button_event, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_t *talk_label = lv_label_create(talk_button);
    lv_label_set_text(talk_label, "TALK");
    lv_obj_center(talk_label);

    lv_obj_t *footer = lv_label_create(screen);
    lv_label_set_text(footer, "XIAOZHI AI  |  HOLD TALK");
    lv_obj_set_style_text_color(footer, lv_color_hex(0x9CA3AF), LV_PART_MAIN);
    lv_obj_align(footer, LV_ALIGN_BOTTOM_MID, 0, -8);

    err = board_touch_ft6336_lvgl_init(s_display);
    if (err != ESP_OK) {
        lv_label_set_text(s_touch_feedback, "TOUCH INPUT: NOT DETECTED");
        ESP_LOGW(TAG, "LVGL touch input unavailable: %s", esp_err_to_name(err));
    }

    lvgl_port_unlock();
    ESP_LOGI(TAG, "LVGL status screen initialized; FT6336 input is read-only");
    return ESP_OK;
}

void app_ui_set_ai_status(const char *status)
{
    if (status == NULL) return;
    if (s_display == NULL) {
        snprintf(s_ai_status, sizeof(s_ai_status), "%s", status);
        return;
    }
    if (lvgl_port_lock(1000)) {
        snprintf(s_ai_status, sizeof(s_ai_status), "%s", status);
        network_status_timer(NULL);
        lvgl_port_unlock();
    } else {
        snprintf(s_ai_status, sizeof(s_ai_status), "%s", status);
    }
}
