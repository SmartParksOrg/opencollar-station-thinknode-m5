# The protocol logic is always built, so it stays compiling. The part that joins it to the
# radio exists only in a firmware that may transmit.
set(sources "lp0_station_core.c" "stored_summary.c")
if(CONFIG_STATION_RADIO_TX_ENABLE)
    list(APPEND sources "lp0_station.c")
endif()

idf_component_register(
    SRCS ${sources}
    INCLUDE_DIRS "include"
    REQUIRES lp0_core radio
    PRIV_REQUIRES capture frame_log heard timekeeping nvs_flash esp_timer bootloader_support
)
