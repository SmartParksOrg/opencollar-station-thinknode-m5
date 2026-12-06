# The portable LP0 core, taken from the collar firmware (see LICENSING.md). Compiled into
# the firmware and called by nothing before M4.
idf_component_register(
    SRCS "src/lp0_codec.c" "src/lp0_crypto.c" "src/lp0_timing.c" "src/lp0_profile.c"
         "src/lp0_channel_plan.c" "src/lp0_handover.c" "src/lp0_signal.c"
         "port/lp0_port_mbedtls.c" "port/lp0_port_radio.c"
    INCLUDE_DIRS "include" "port"
    PRIV_REQUIRES mbedtls
)
# The firmware's own files are kept as they are; one of their comparisons is always false
# on these types.
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-type-limits)
