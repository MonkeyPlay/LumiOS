/* Runs on the computer:  cc -Wall -fsanitize=address,undefined -Imain main/host_test/speech_gate_test.c \
 *                           main/speech_gate.c -o /tmp/gate_test && /tmp/gate_test */
#include "speech_gate.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static speech_gate_t s_gate;
static int s_index, s_last, s_passed;
static bool s_accept = true;

/* The first sample carries the block's number, to check that order and content survive. */
static bool collect(const int16_t *pcm, void *ctx)
{
    (void)ctx;
    assert(pcm[0] > s_last);
    s_last = pcm[0];
    s_passed++;
    return s_accept;
}

static bool feed(int blocks, int step)
{
    int16_t pcm[GATE_BLOCK];
    bool ok = true;
    while (blocks--) {
        for (int i = 0; i < GATE_BLOCK; i++) {
            pcm[i] = i % 2 ? step : 0;
        }
        pcm[0] = ++s_index;
        ok = speech_gate_push(&s_gate, pcm, collect, NULL);
    }
    return ok;
}

static void start(void)
{
    speech_gate_reset(&s_gate);
    s_index = s_last = s_passed = 0;
}

int main(void)
{
    start();
    feed(200, 10);
    assert(s_passed == 0); /* silence: nothing */

    start();
    feed(50, 10), feed(1, 3000), feed(50, 10);
    assert(s_passed == 0); /* a finger tap: nothing */

    start();
    feed(50, 10), feed(40, 500), feed(80, 10);
    /* The first loud block is still held when the second opens the gate. */
    assert(s_passed == GATE_BEFORE - 1 + 40 + GATE_AFTER);
    int once = s_passed;
    feed(40, 500), feed(80, 10); /* a long pause is shortened, both parts pass */
    assert(s_passed == 2 * once);

    start();
    feed(5, 10), feed(30, 500), feed(5, 10), feed(30, 500);
    assert(s_passed == 70); /* a short pause is untouched */

    start();
    feed(100, 200);
    assert(s_passed == 100); /* loud background: everything */

    start();
    feed(20, 10);
    s_accept = false;
    assert(!feed(2, 500)); /* a full receiver is reported */
    s_accept = true;

    speech_gate_reset(&s_gate);
    static const speech_gate_t empty;
    assert(!memcmp(&s_gate, &empty, sizeof(empty))); /* nothing said is left */
    puts("speech gate: all passed");
    return 0;
}
