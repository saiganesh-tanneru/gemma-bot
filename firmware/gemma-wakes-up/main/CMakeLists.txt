idf_component_register(
    SRCS "main.c" "display.c" "audio.c" "servo.c" "board_io.c" "wifi_radio.c" "ota_update.c" "gemma_nvs.c"
    INCLUDE_DIRS "."
    REQUIRES gemma_logic esp_driver_gpio esp_driver_spi esp_driver_i2c esp_driver_ledc esp_driver_i2s esp_timer
             nvs_flash esp_wifi esp_event esp_netif wifi_provisioning bt esp_https_ota app_update
             esp_http_client mbedtls esp-tls protocomm
    EMBED_FILES "${CMAKE_SOURCE_DIR}/../../assets/gemma-baby-yawn.wav"
)
