idf_component_register(
    SRCS "main.c" "board.c" "ui.c" "font_cn_20.c" "font_cn_28.c"
         "config.c" "store.c" "link.c" "setup.c" "ble.c" "net.c" "verify.c"
         "audio.c" "resample.c" "camera.c" "tools.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES live live_esp32 esp_board_manager gen_bmgr_codes gc4023 p4_wireless
                  esp_wifi esp_netif esp_event nvs_flash esp_timer esp_http_client esp_app_format
                  mbedtls json bt esp_mm esp_driver_ppa)

# The SDK has no setting for the voice, main.c adds it.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=live_session_create")
