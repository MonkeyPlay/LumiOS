if(CONFIG_LUMIOS_VOICE_ITO)
    set(voice "../ito/voice.c" "../ito/resample.c")
else()
    set(voice "voice_pico.c")
endif()

idf_component_register(
    SRCS "main.c" "audio.c" "yawn.c" "display.c" "selftest.c" "speech_gate.c" "chat.c" "pets/pip.c" ${voice}
    INCLUDE_DIRS "."
)

# `flash` also writes the default voice (get it once with components/tts/fetch_voice.py).
if(NOT CONFIG_LUMIOS_VOICE_ITO)
    esptool_py_flash_to_partition(flash "voice" "${CMAKE_CURRENT_LIST_DIR}/../components/tts/voice/voice.bin")
endif()
