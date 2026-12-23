file(GLOB engine_srcs
    engine/conformer/src/*.cpp
    engine/tlib/src/*.cpp
    engine/tlib_ops/src/*.cpp
    engine/tlib_ops/src_esp32s3/*.cpp
    engine/tlib_ops/src_esp32s3/*.s)

idf_component_register(
    SRCS src/stt.cpp src/stt_decoder.cpp src/stt_lm_data.S src/stt_model.cpp src/stt_port_esp.cpp ${engine_srcs}
    INCLUDE_DIRS include
    PRIV_INCLUDE_DIRS src engine/config engine/tlib/inc engine/tlib_ops/inc engine/conformer/inc
    PRIV_REQUIRES esp_partition esp_timer heap)

target_compile_options(${COMPONENT_LIB} PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra -Wno-unused-const-variable>)

# The word list and language model of the decoder
set(lm_file ${COMPONENT_DIR}/src/stt_lm.bin)
set_source_files_properties(src/stt_lm_data.S PROPERTIES
    COMPILE_DEFINITIONS "STT_LM_FILE=\"${lm_file}\""
    OBJECT_DEPENDS ${lm_file})
