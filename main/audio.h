#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#define AUDIO_RATE  16000
#define AUDIO_BLOCK 320 /* 20 ms */

esp_err_t audio_init(void);

/* Before deep sleep: switches both codecs and the amplifier off. */
void audio_shut_down(void);

/* Pass live 16-bit mono sound to `on_block`, AUDIO_BLOCK samples at a time, until
 * *keep_going is false and `tail` more blocks were passed, `max` samples were passed or
 * on_block returns false.
 * on_block must return within a few milliseconds. Returns the samples passed. */
size_t audio_listen(size_t max, volatile bool *keep_going, int tail,
                    bool (*on_block)(const int16_t *pcm, void *ctx), void *ctx);

/* Record 16-bit mono until *keep_going is false or `max` samples are stored. */
size_t audio_record(int16_t *out, size_t max, volatile bool *keep_going);

/* Play 16-bit mono, blocking. on_level (optional) gets 0-100 for each block. */
void audio_play(const int16_t *pcm, size_t count, void (*on_level)(int percent));

void audio_set_volume(int percent);

int audio_rms(const int16_t *pcm, size_t count);

/* Loudness of speech as 0-100, for moving a mouth. */
int audio_level(const int16_t *pcm, size_t count);
