# The protocol logic and the messages are always built, so they stay compiling. The part that
# joins them to the radio exists only in a firmware that may transmit.
set(sources "lp0_tracker_core.c" "tracker_messages.c" "tracker_log.c")
if(CONFIG_STATION_RADIO_TX_ENABLE)
    list(APPEND sources "lp0_tracker.c")
endif()

idf_component_register(
    SRCS ${sources}
    INCLUDE_DIRS "include"
    REQUIRES lp0_core lp0_station radio frame_log
    PRIV_REQUIRES board capture timekeeping nvs_flash esp_timer esp_system esp_driver_tsens
                  bootloader_support
)
