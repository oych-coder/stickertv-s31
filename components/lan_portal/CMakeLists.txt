idf_component_register(
    SRCS "src/lan_portal.c" "src/lan_portal_selftest.c"
    INCLUDE_DIRS "include"
    EMBED_FILES "assets/index.html.gz"
    REQUIRES esp_wifi esp_netif esp_event esp_http_server app_update nvs_flash bsp sticker_core audio_engine esp_timer esp_app_format lwip
)
