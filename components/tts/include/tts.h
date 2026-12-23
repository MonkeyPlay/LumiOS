/* Offline English text-to-speech (SVOX Pico): 16 kHz, 16-bit, mono.
 *
 *   tts_t *tts;
 *   if (tts_open(TTS_VOICE_PARTITION, "voice", &tts) == TTS_OK) {
 *       tts_speak(tts, "Hello!", 100, 90, on_pcm, NULL);
 *       tts_close(tts);
 *   }
 *
 * tts_speak() runs on the calling task and is not reentrant. The task needs
 * TTS_STACK bytes of stack on top of what the callback uses.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TTS_RATE     16000
#define TTS_BLOCK    320 /* samples per callback (20 ms), same as AUDIO_BLOCK */
#define TTS_MAX_TEXT 400 /* bytes, without the terminator */
#define TTS_STACK    4096

typedef struct tts tts_t;

typedef enum {
    TTS_OK = 0,
    TTS_STOPPED,       /* the callback asked to stop */
    TTS_ERR_ARG,       /* NULL pointer, or pitch or speed outside 50-200 */
    TTS_ERR_TEXT,      /* too long, or nothing in it can be spoken */
    TTS_ERR_NO_VOICE,  /* partition or file not found */
    TTS_ERR_BAD_VOICE, /* not a voice image, or damaged */
    TTS_ERR_NO_MEM,
    TTS_ERR_ENGINE,
} tts_result_t;

typedef enum {
    TTS_VOICE_PARTITION, /* name = flash partition label; read in place */
    TTS_VOICE_FILE,      /* name = file path; copied to PSRAM (1.43 MB) */
} tts_voice_source_t;

/* Gets each block as soon as it is ready. All blocks hold TTS_BLOCK samples
 * except the last. Return false to stop. Must not call tts_*(). */
typedef bool (*tts_pcm_cb_t)(const int16_t *pcm, size_t count, void *ctx);

/* On failure *out is NULL and nothing stays allocated. */
tts_result_t tts_open(tts_voice_source_t source, const char *name, tts_t **out);

/* Pitch and speed are percentages, 100 = normal, 50-200. Text is UTF-8; anything
 * that could act as engine markup is removed. */
tts_result_t tts_speak(tts_t *tts, const char *text, int pitch, int speed,
                       tts_pcm_cb_t on_pcm, void *ctx);

/* Returns all memory. NULL is allowed. */
void tts_close(tts_t *tts);

const char *tts_result_name(tts_result_t result);

#ifdef __cplusplus
}
#endif
