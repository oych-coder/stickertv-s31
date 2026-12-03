idf_component_register(
    SRCS "app_main.c" "dev_cli.c"
    INCLUDE_DIRS "."
    REQUIRES bsp ui_engine audio_engine sticker_core apps lan_portal esp_psram spi_flash esp_timer esp_driver_uart esp_driver_usb_serial_jtag esp_app_format
)
