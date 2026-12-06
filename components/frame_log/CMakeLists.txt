idf_component_register(
    SRCS "frame_log.c" "frame_log_core.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_partition nvs_flash
)
