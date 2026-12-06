idf_component_register(
    SRCS "control.c" "control_line.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES board radio capture frame_log lp0_station timekeeping esp_app_format esp_timer
)
