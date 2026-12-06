idf_component_register(
    SRCS "transfer_serial.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_driver_uart vfs
)
