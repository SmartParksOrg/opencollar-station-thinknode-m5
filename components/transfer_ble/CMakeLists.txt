idf_component_register(
    SRCS "transfer_ble.c" "ble_code.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES bt capture esp_timer
)
