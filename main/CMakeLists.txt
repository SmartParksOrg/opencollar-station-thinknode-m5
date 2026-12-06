idf_component_register(
    SRCS "main.c"
    # lp0_core and lp0_station are required so that CI compiles them for the station; nothing
    # calls them until the station mode is wired to the radio.
    PRIV_REQUIRES lp0_core lp0_station frame_log control heard board radio ui timekeeping capture transfer_serial transfer_ble nvs_flash esp_app_format
)
