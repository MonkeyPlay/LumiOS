idf_component_register(SRCS "main.c" PRIV_REQUIRES tts esp_timer heap esp_rom)
partition_table_get_partition_info(voice_offset "--partition-name voice" "offset")
if(voice_offset)
    # `flash` also writes the voice. Run fetch_voice.py first.
    esptool_py_flash_to_partition(flash "voice" "${CMAKE_CURRENT_LIST_DIR}/../../voice/voice.bin")
endif()
