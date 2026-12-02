idf_component_register(
    SRCS "app_main.c"
    INCLUDE_DIRS "."
    REQUIRES bsp ui_engine audio_engine sticker_core apps lan_portal esp_psram spi_flash esp_timer
)
