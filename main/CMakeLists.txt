idf_component_register(
    SRCS "app_main.c" "display.c" "touch.c" "app_ui.c" "camera.c" "imu.c" "audio.c" "audio_stream.cpp" "network.c" "xiaozhi.c"
    INCLUDE_DIRS "."
    REQUIRES
        storage
        esp_system
        log
        spi_flash
        esp_driver_i2c
        esp_driver_gpio
        esp_driver_spi
        esp_lcd
        lvgl
        esp_lvgl_port
        esp32-camera
        esp_driver_i2s
        esp_codec_dev
        esp_xiaozhi
        esp-opus-encoder
        esp-opus
        esp_timer
        esp_wifi
        esp_event
        esp_netif
        nvs_flash
        wifi_provisioning
        bt
)
