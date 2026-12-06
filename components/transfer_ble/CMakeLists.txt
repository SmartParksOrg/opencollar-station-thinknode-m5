idf_component_register(
    SRCS "transfer_ble.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES bt capture esp_timer
)
