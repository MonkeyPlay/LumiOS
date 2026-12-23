idf_component_register(
    SRCS "main.c" "audio.c" "display.c" "selftest.c" "speech_gate.c" "chat.c" "pets/pip.c"
    INCLUDE_DIRS "."
)

# `flash` also writes Pip's voice (get it once with components/tts/fetch_voice.py).
partition_table_get_partition_info(voice_offset "--partition-name voice" "offset")
if(voice_offset)
    esptool_py_flash_to_partition(flash "voice" "${CMAKE_CURRENT_LIST_DIR}/../components/tts/voice/voice.bin")
endif()
