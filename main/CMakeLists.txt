idf_component_register(
    SRCS "main.c"
    # The receive-only firmware compiles the LP0 core and the protocol logic of the station and
    # the test tracker too, so they stay compiling; it calls none of them.
    PRIV_REQUIRES lp0_core lp0_station lp0_tracker frame_log control heard board radio ui timekeeping capture transfer_serial transfer_ble nvs_flash esp_app_format
)
