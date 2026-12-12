idf_component_register(
    SRCS "transfer_ble.c" "ble_code.c" "ble_policy.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES bt capture esp_timer nvs_flash
)
