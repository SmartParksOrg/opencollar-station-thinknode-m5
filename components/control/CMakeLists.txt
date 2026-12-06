idf_component_register(
    SRCS "control.c" "control_line.c" "control_ota.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES board radio capture frame_log lp0_station timekeeping ui esp_app_format esp_timer app_update mbedtls
)
