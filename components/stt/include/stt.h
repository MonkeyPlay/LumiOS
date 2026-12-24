// On-device English speech recognition: 16 kHz 16 bit mono audio in, lower-case text out.
//
//   stt_open()                      loads tables, takes all memory, starts the helper task
//   stt_push() ... stt_push()       while recording; copies and returns at once
//   stt_transcribe()                after release; blocks for seconds, then ready for the
//                                   next utterance
//   stt_close()                     stops the tasks and returns all memory
//
// Only one recogniser can be open at a time. Except for stt_cancel(), call the functions
// from one task, or make sure yourself that calls do not overlap.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define STT_SAMPLE_RATE   16000
#define STT_MAX_AUDIO_MS  8280            // longest supported utterance (23 chunks)
#define STT_MODEL_BYTES   13828096        // exact size of model.bin
#define STT_SRAM_DEFAULT  (64 * 1024)
#define STT_SRAM_MIN      (32 * 1024)
#define STT_TEXT_MAX      512             // enough for any utterance in normal speech
#define STT_TRANSCRIBE_STACK 4096         // free stack the task calling stt_transcribe() needs

typedef enum {
    STT_OK = 0,
    STT_ERR_ARG,          // invalid argument or configuration
    STT_ERR_BUSY,         // a recogniser is already open
    STT_ERR_NO_MODEL,     // partition or file not found, or it cannot be mapped or opened
    STT_ERR_BAD_MODEL,    // found, but it is not the model this engine was built for
    STT_ERR_NO_SRAM,      // no free internal block of the requested size
    STT_ERR_NO_PSRAM,
    STT_ERR_NO_TASK,      // the helper tasks could not be started (usually internal RAM)
    STT_ERR_OVERRUN,      // audio arrives faster than it is processed; nothing was taken
    STT_ERR_FULL,         // maximum utterance length reached; nothing was taken
    STT_ERR_IO,           // reading the model failed while transcribing
    STT_ERR_CANCELLED,
} stt_err_t;

typedef enum {
    STT_MODEL_PARTITION,  // memory-mapped data partition, location = partition label
    STT_MODEL_FILE,       // file streamed through PSRAM, location = path, e.g. on microSD
} stt_model_source_t;

typedef enum {
    STT_DECODER_BEAM,     // prefers sentences made of known words
    STT_DECODER_GREEDY,   // the most likely letters, for comparison
} stt_decoder_t;

// Names the decoder should know, see extra_words
#define STT_EXTRA_WORDS   "pip lumi capybara"

typedef struct {
    stt_model_source_t source;
    const char *location;
    uint32_t max_audio_ms;   // up to STT_MAX_AUDIO_MS; decides the PSRAM needed
    uint32_t sram_bytes;     // one contiguous internal block. Same text with any size, see README
    void *sram_block;        // use this block of sram_bytes, aligned to 64 bytes, and leave it to
                             // the caller. NULL: taken by stt_open(), returned by stt_close()
    void *psram_block;       // the same for PSRAM: psram_bytes, at least what
    uint32_t psram_bytes;    // stt_memory_needed() says, aligned to 64 bytes. NULL: taken and returned
    float input_gain;        // factor applied to the audio, 1 = unchanged
    int helper_core;         // 0 or 1. Call stt_transcribe() on the other core. -1 = the
                             // core that does not call stt_open()
    int helper_priority;     // keep below the audio task and the display task
    stt_decoder_t decoder;
    const char *extra_words; // for the beam decoder: words, such as names, that are likely to
                             // be said. Separated by spaces, letters and ' only; others are
                             // skipped. About 500 letters in total. Copied. May be NULL
} stt_config_t;

#define STT_CONFIG_DEFAULT() {           \
    .source = STT_MODEL_PARTITION,       \
    .location = "model",                 \
    .max_audio_ms = STT_MAX_AUDIO_MS,    \
    .sram_bytes = STT_SRAM_DEFAULT,      \
    .sram_block = NULL,                  \
    .psram_block = NULL,                 \
    .psram_bytes = 0,                    \
    .input_gain = 1.0f,                  \
    .helper_core = -1,                   \
    .helper_priority = 3,                \
    .decoder = STT_DECODER_BEAM,         \
    .extra_words = STT_EXTRA_WORDS,      \
}

typedef struct {
    uint32_t audio_ms;            // length of the utterance
    uint32_t transcribe_ms;       // whole stt_transcribe() call
    uint32_t preencode_ms;        // time spent on audio chunks, mostly while recording
    uint32_t preencode_max_ms;    // slowest chunk; must stay below 360 for live audio
    uint32_t model_wait_ms;       // part of transcribe_ms spent waiting for file reads
    uint32_t sram_peak;           // used in the internal block
    uint32_t sram_total;          // all internal RAM held: block, stacks, file buffer
    uint32_t psram_peak;          // used in the PSRAM work area
    uint32_t psram_total;         // all PSRAM held
    uint32_t helper_stack_free;   // smallest free stack of the helper tasks so far
    uint32_t audio_rms;           // level of the input, full scale is 32767
    uint32_t audio_peak;
    uint32_t text_length;         // of the complete text, larger than the buffer if cut off
    uint32_t decode_ms;           // part of transcribe_ms spent turning scores into text
} stt_stats_t;

typedef struct stt_recogniser *stt_handle_t;

// On failure nothing stays allocated and *out is NULL.
stt_err_t stt_open(const stt_config_t *config, stt_handle_t *out);

// Takes all samples or none (STT_ERR_OVERRUN, STT_ERR_FULL). Never waits. About 1.4 s of
// audio can be ahead of the processing.
stt_err_t stt_push(stt_handle_t h, const int16_t *samples, size_t count);

// Writes zero-terminated text, "" if nothing was recognised. stats may be NULL. The
// utterance is discarded in every case.
stt_err_t stt_transcribe(stt_handle_t h, char *text, size_t text_size, stt_stats_t *stats);

// The same for the audio pushed so far, but keeps it: more can be pushed afterwards. For
// starting early, at a pause that may turn out not to be the end. Returns STT_ERR_CANCELLED
// after the current model layer once *stop is true. Do not push while it runs.
stt_err_t stt_try(stt_handle_t h, char *text, size_t text_size, stt_stats_t *stats, const volatile bool *stop);

// Discards the audio pushed so far.
void stt_reset(stt_handle_t h);

// Makes a running stt_transcribe() return STT_ERR_CANCELLED after the current model layer.
// May be called from another task. No effect if none is running.
void stt_cancel(stt_handle_t h);

// Must not be called while another function is running. NULL is allowed.
void stt_close(stt_handle_t h);

// Memory stt_open() will ask for. sram_bytes includes stacks and buffers, largest_sram is
// the biggest single block.
stt_err_t stt_memory_needed(const stt_config_t *config, uint32_t *sram_bytes,
                            uint32_t *largest_sram, uint32_t *psram_bytes);

const char *stt_err_name(stt_err_t err);

#ifdef __cplusplus
}
#endif
