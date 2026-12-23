#pragma once

#include <stddef.h>
#include <stdint.h>

/* The sound of a sleepy yawn, made as it plays: 16 kHz mono, YAWN_BLOCKS blocks. */
#define YAWN_BLOCK  320
#define YAWN_BLOCKS 88 /* 1.76 s, as long as the mouth is open */

typedef struct {
    float phase, tilt;
    float y1[3], y2[3]; /* one resonance each */
    uint32_t noise;
    int at;
} yawn_t;

/* Start with a zeroed yawn_t. */
void yawn_next(yawn_t *y, int16_t *pcm);
