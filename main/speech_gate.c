#include "speech_gate.h"

#include <stdlib.h>
#include <string.h>

/* Levels are the mean step between neighbouring samples. That ignores hum and rumble but
 * keeps the soft hiss of an s or f. */
#define LEVEL_MIN   28  /* never treat anything quieter as speech */
#define FLOOR_MAX   60  /* a much louder background keeps the gate open */
#define FLOOR_TIMES 2   /* speech is this much louder than the background */
#define PEAK_PART   8   /* and, once it started, at least this fraction of its peak */
#define ONSET       2   /* loud blocks in a row that open the gate; a tap is shorter */

void speech_gate_reset(speech_gate_t *g)
{
    memset(g, 0, sizeof(*g));
}

int speech_gate_level(const int16_t *pcm)
{
    int32_t sum = 0;
    for (int i = 1; i < GATE_BLOCK; i++) {
        sum += abs(pcm[i] - pcm[i - 1]);
    }
    return sum / (GATE_BLOCK - 1);
}

bool speech_gate_push(speech_gate_t *g, const int16_t *pcm, gate_out_t out, void *ctx)
{
    int level = speech_gate_level(pcm);
    /* The background is the quietest sound so far; a recording is too short for it to change. */
    if (g->floor == 0 || level < g->floor) {
        g->floor = level > 0 ? level : 1;
    }
    int floor = g->floor < FLOOR_MAX ? g->floor : FLOOR_MAX;
    int limit = floor * FLOOR_TIMES > LEVEL_MIN ? floor * FLOOR_TIMES : LEVEL_MIN;
    if (g->remaining) {
        g->peak = level > g->peak ? level : g->peak;
        limit = g->peak / PEAK_PART > limit ? g->peak / PEAK_PART : limit;
    }
    g->loud = level > limit ? g->loud + 1 : 0;
    if (g->loud >= ONSET || (g->loud && g->remaining)) {
        g->remaining = GATE_AFTER + 1;
    }

    if (g->remaining == 0) {
        int slot = (g->first + g->count) % GATE_BEFORE;
        memcpy(g->held[slot], pcm, sizeof(g->held[slot]));
        if (g->count < GATE_BEFORE) {
            g->count++;
        } else {
            g->first = (g->first + 1) % GATE_BEFORE;
        }
        return true;
    }

    g->remaining--;
    for (; g->count; g->count--, g->first = (g->first + 1) % GATE_BEFORE) {
        g->heard++;
        if (!out(g->held[g->first], ctx)) {
            return false;
        }
    }
    g->heard++;
    return out(pcm, ctx);
}
