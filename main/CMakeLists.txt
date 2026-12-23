if(CONFIG_LUMIOS_VOICE_ITO)
    set(chosen "../ito/voice.c" "../ito/resample.c")
else()
    set(chosen "voice_pico.c")
endif()

if(CONFIG_LUMIOS_CHAT_WIFI)
    list(APPEND chosen "link.c")
endif()

idf_component_register(
    SRCS "main.c" "audio.c" "yawn.c" "display.c" "selftest.c" "speech_gate.c" "chat.c" "pets/pip.c" ${chosen}
    INCLUDE_DIRS "."
)

# `flash` also writes the default voice (get it once with components/tts/fetch_voice.py).
if(NOT CONFIG_LUMIOS_VOICE_ITO)
    esptool_py_flash_to_partition(flash "voice" "${CMAKE_CURRENT_LIST_DIR}/../components/tts/voice/voice.bin")
endif()
