idf_component_register(
    SRCS "main.c"
    # lp0_core is required so that CI compiles it for the station; nothing calls it before M4.
    PRIV_REQUIRES lp0_core frame_log board radio display capture transfer_serial esp_app_format
)
