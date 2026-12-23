#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Passes on speech and drops the silence before, after and between it, so the recogniser
 * has less to work through. A little sound on both sides is kept, because words often
 * start and end softly. In a noisy room everything passes. No LVGL or ESP-IDF calls. */

#define GATE_BLOCK  320 /* 20 ms at 16 kHz */
#define GATE_BEFORE 15  /* blocks kept from before speech starts */
#define GATE_AFTER  12  /* blocks passed on after the last loud one */

typedef bool (*gate_out_t)(const int16_t *pcm, void *ctx); /* gets GATE_BLOCK samples */

typedef struct {
    int16_t held[GATE_BEFORE][GATE_BLOCK]; /* the latest sound not passed on */
    int first, count;
    int peak;       /* loudest block of speech so far */
    int floor;      /* level of the background, 0 before the first block */
    int loud;       /* loud blocks in a row */
    int remaining;  /* blocks to pass on before closing, 0 = closed */
    unsigned heard; /* blocks passed on so far */
} speech_gate_t;

/* Also wipes the sound held from last time. */
void speech_gate_reset(speech_gate_t *g);

/* How loud a block is, on the scale the gate uses. */
int speech_gate_level(const int16_t *pcm);

/* Feed one block. Returns false if `out` did. */
bool speech_gate_push(speech_gate_t *g, const int16_t *pcm, gate_out_t out, void *ctx);
