#include "app_ui.h"

#include "display.h"
#include "touch.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "lvgl.h"

#define UI_LCD_H_RES 320
#define UI_LCD_V_RES 240
#define UI_DRAW_BUFFER_LINES 40

static const char *TAG = "APP_UI";
static lv_disp_t *s_display;
static lv_obj_t *s_touch_feedback;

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

    lv_obj_t *status = lv_label_create(screen);
    lv_label_set_text(status,
                      "DISPLAY   ST7789 / LVGL\n"
                      "TOUCH      FT6336 input\n"
                      "NETWORK  not configured\n"
                      "AI             offline\n"
                      "SD             see UART diagnostics");
    lv_obj_set_style_text_color(status, lv_color_hex(0xE5E7EB), LV_PART_MAIN);
    lv_obj_align(status, LV_ALIGN_CENTER, 0, -18);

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

    lv_obj_t *footer = lv_label_create(screen);
    lv_label_set_text(footer, "HARDWARE BRING-UP  |  BUILD 0.6");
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
