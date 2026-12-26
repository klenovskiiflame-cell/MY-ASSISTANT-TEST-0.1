
idf_component_register(
    SRCS
        "app_main.c"
    INCLUDE_DIRS
        "."
    REQUIRES
        storage
        esp_system
        log
        spi_flash
        esp_driver_i2c
        esp_driver_gpio
)
