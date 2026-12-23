#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Pip's voice, 16 kHz mono. voice_pico.c is the default. With CONFIG_LUMIOS_VOICE_ITO it
 * is ito/voice.c, which is not in the repository. */

/* Gets sound as it is needed and must block while it plays. May run on another task. */
typedef void (*voice_pcm_cb_t)(const int16_t *pcm, size_t count, void *ctx);

/* Call once, after the memory card was mounted. `fast` is internal RAM the voice may use
 * while speaking, aligned to 64 bytes. False: Pip has no voice. */
bool voice_init(void *fast, size_t size);

/* Speak and return when finished: "ok" or what went wrong. Do not use while listening. */
const char *voice_say(const char *text, voice_pcm_cb_t on_pcm, void *ctx);
