if(CONFIG_LUMIOS_VOICE_ITO)
    set(chosen "../ito/voice.c" "../ito/resample.c")
else()
    set(chosen "voice_pico.c")
endif()

if(CONFIG_LUMIOS_CHAT_WIFI)
    list(APPEND chosen "net.c" "link.c" "claude.c" "reply.c")
    set(texts "../relay/pip.txt")
endif()

if(CONFIG_LUMIOS_VIDEO_TEST)
    list(APPEND chosen "video.c")
endif()

idf_component_register(
    SRCS "main.c" "audio.c" "yawn.c" "sounds.c" "display.c" "selftest.c" "speech_gate.c" "chat.c" "motion.c" "moves.c" "power.c" "battery.c" "nap.c" "deep_sleep.c" "pets/pip.c" "pets/glass.c" ${chosen}
    INCLUDE_DIRS "."
    EMBED_TXTFILES ${texts}
)

# `flash` also writes the default voice (get it once with components/tts/fetch_voice.py).
if(NOT CONFIG_LUMIOS_VOICE_ITO)
    esptool_py_flash_to_partition(flash "voice" "${CMAKE_CURRENT_LIST_DIR}/../components/tts/voice/voice.bin")
endif()
