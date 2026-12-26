idf_component_register(
    SRCS "app_main.c"
    INCLUDE_DIRS "."
    REQUIRES storage esp_system esp_log spi_flash
)
