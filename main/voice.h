#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Pip's voice, 16 kHz mono. voice_pico.c is the default. With CONFIG_LUMIOS_VOICE_ITO it
 * is ito/voice.c, which is not in the repository. */

/* Gets sound as it is needed and must block while it plays. May run on another task. */
typedef void (*voice_pcm_cb_t)(const int16_t *pcm, size_t count, void *ctx);

/* Call once, after the memory card was mounted. The voice may use `fast` (internal RAM) and
 * `big` (PSRAM) while speaking, both aligned to 64 bytes. False: Pip has no voice. */
bool voice_init(void *fast, size_t fast_size, void *big, size_t big_size);

/* Optional: get ready while waiting for the words, so that voice_say() starts sooner. Uses
 * both blocks until voice_say() or voice_cancel(). */
void voice_prepare(void);
void voice_cancel(void);

/* In percent of Pip's normal speed, for everything said from now on. */
void voice_speed(int percent);

/* Whether on_pcm plays the sound, as it does unless told otherwise. False when it only keeps
 * it: then nothing may be added to bridge a slow moment. */
void voice_live(bool live);

/* Speak and return when finished: "ok" or what went wrong. Do not use while listening. */
const char *voice_say(const char *text, voice_pcm_cb_t on_pcm, void *ctx);
