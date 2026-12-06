idf_component_register(
    SRCS "display.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES board esp_driver_spi esp_driver_gpio
    # The Smart Parks logo as a binary PBM, made by tools/make_logo_bitmap.py.
    EMBED_FILES "logo_200x200.pbm"
)
