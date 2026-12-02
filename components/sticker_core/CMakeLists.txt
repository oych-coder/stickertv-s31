idf_component_register(
    SRCS "src/sticker_core.c"
    INCLUDE_DIRS "include"
    EMBED_FILES "assets/fallback_sticker.stv"
    REQUIRES nvs_flash esp_partition esp_psram bsp
)
