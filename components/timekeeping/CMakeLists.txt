idf_component_register(
    SRCS "timekeeping.c" "time_formats.c" "gnss_policy.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES board esp_timer esp_driver_i2c esp_driver_uart nvs_flash
)
