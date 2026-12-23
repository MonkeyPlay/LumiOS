file(GLOB pico_srcs "${CMAKE_CURRENT_LIST_DIR}/pico/*.c")

idf_component_register(
    SRCS "tts.c" "port_esp.c" ${pico_srcs}
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "." "pico"
    PRIV_REQUIRES esp_partition esp_rom heap
)

# Pico relies on integers wrapping around; the rest are warnings in its sources
set_source_files_properties(${pico_srcs} PROPERTIES COMPILE_OPTIONS
    "-O2;-fwrapv;-Wno-implicit-fallthrough;-Wno-maybe-uninitialized;-Wno-unused-but-set-variable;-Wno-unused-function")
