idf_component_register(
    SRCS "heard.c" "heard_list.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_timer
)
