/* touch /tmp/sdkconfig.h && cc -Wall -I/tmp -I.. nap_test.c ../nap.c -o /tmp/nap_test && /tmp/nap_test */
#include <assert.h>
#include <stdio.h>

#include "nap.h"

#define MIN 60000u

/* Runs from *now for `ms`; returns the last stage and counts the goodbyes. */
static nap_stage_t run(nap_t *n, uint32_t *now, uint32_t ms, bool in_use, bool plugged, int *said)
{
    nap_stage_t s = NAP_BRIGHT;
    for (uint32_t i = 0; i < ms; i += 30) {
        *now += 30;
        s = nap_step(n, *now, in_use, plugged);
        *said += s == NAP_GOODBYE;
    }
    return s;
}

static void day(uint32_t now)
{
    nap_t n = {.used = now, .plugged = now};
    int said = 0;
    assert(run(&n, &now, 29000, false, false, &said) == NAP_BRIGHT);
    assert(run(&n, &now, 2 * MIN, false, false, &said) == NAP_DIM && said == 0);
    assert(run(&n, &now, MIN, false, false, &said) == NAP_DARK && said == 1);
    assert(run(&n, &now, 6 * MIN, false, false, &said) == NAP_DARK && said == 1);
    assert(run(&n, &now, MIN, false, false, &said) == NAP_DEEP && said == 1);
    /* used again: starts over, with a new goodbye */
    assert(run(&n, &now, 300, true, false, &said) == NAP_BRIGHT);
    assert(run(&n, &now, 4 * MIN, false, false, &said) == NAP_DARK && said == 2);
    /* plugged in: the screen comes back, but stays faded, and never goes off */
    assert(run(&n, &now, 60 * MIN, false, true, &said) == NAP_DIM && said == 2);
    /* the time counts from when it was unplugged */
    assert(run(&n, &now, 2 * MIN, false, false, &said) == NAP_DIM);
    assert(run(&n, &now, 2 * MIN, false, false, &said) == NAP_DARK && said == 3);
}

int main(void)
{
    day(0);
    day(UINT32_MAX - 5 * MIN); /* the clock starts over after 49 days */
    puts("ok");
    return 0;
}
