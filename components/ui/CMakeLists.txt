idf_component_register(
    SRCS "ui.c" "screen.c" "menu.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES board display radio capture frame_log lp0_station lp0_tracker timekeeping transfer_ble
                  esp_driver_gpio esp_adc esp_timer esp_app_format nvs_flash
    # The screen font as a binary PBM, made by tools/make_logo_bitmap.py from DejaVu Sans Mono.
    # The Smart Parks logo for the About screen, made by the same tool from assets/brand/logo-stacked.svg.
    EMBED_FILES "font_10x18.pbm" "logo_100x100.pbm"
)
