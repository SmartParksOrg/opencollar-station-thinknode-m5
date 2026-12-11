idf_component_register(
    SRCS "control.c" "control_line.c" "control_ota.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES board radio capture frame_log heard lp0_station lp0_tracker timekeeping ui transfer_ble esp_app_format esp_timer app_update mbedtls
)
