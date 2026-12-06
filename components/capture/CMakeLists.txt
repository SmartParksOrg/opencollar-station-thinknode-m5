idf_component_register(
    SRCS "capture.c" "station_line.c"
    INCLUDE_DIRS "include"
    REQUIRES radio
    PRIV_REQUIRES timekeeping
)
