idf_component_register(
    SRCS "main.c" "display.c" "audio.c" "servo.c" "board_io.c"
    INCLUDE_DIRS "."
    REQUIRES gemma_logic esp_driver_gpio esp_driver_spi esp_driver_i2c esp_driver_ledc esp_driver_i2s esp_timer
    EMBED_FILES "${CMAKE_SOURCE_DIR}/../../assets/gemma-baby-yawn.wav"
)
