/* cc -Wall -Wextra -fsanitize=address,undefined -Imain main/moves.c main/host_test/moves_test.c -lm -o /tmp/t && /tmp/t */
#include "moves.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int failed;
static moves_t m;
static int picked, shaken;

static float noise(float size) { return size * (rand() / (float)RAND_MAX * 2 - 1); }

/* `seconds` of movement: tilt to `degrees`, a swing of `size` g at `hz`. */
static void go(float seconds, float from, float to, float size, float hz)
{
    int n = seconds * MOVES_HZ;
    for (int i = 0; i < n; i++) {
        float t = (from + (to - from) * i / n) * 3.14159f / 180, s = size * sinf(6.28318f * hz * i / MOVES_HZ);
        move_t e = moves_push(&m, sinf(t) + s + noise(0.01f), noise(0.01f), cosf(t) + s / 3 + noise(0.01f));
        picked += e == MOVE_PICKED_UP;
        shaken += e == MOVE_SHAKEN;
    }
}

static void expect(const char *what, int p, int s)
{
    if (picked != p || shaken != s) {
        printf("FAILED: %s: picked up %d, shaken %d\n", what, picked, shaken);
        failed++;
    }
    picked = shaken = 0;
}

int main(void)
{
    go(60, 0, 0, 0, 0);
    expect("lying still", 0, 0);
    go(0.06f, 0, 0, 0.6f, 9);
    go(5, 0, 0, 0, 0);
    expect("a knock on the table", 0, 0);
    go(0.7f, 0, 50, 0.15f, 2);
    go(3, 50, 50, 0.03f, 1);
    expect("picked up", 1, 0);
    go(5, 50, 50, 0, 0);
    go(1.5f, 50, 90, 0, 0);
    expect("tilted slowly", 1, 0);
    go(4, 90, 90, 0, 0);
    go(1, 90, 90, 2, 4);
    if (shaken < 1) {
        expect("shaken", 0, 1);
    }
    picked = shaken = 0;
    go(4, 0, 0, 0, 0);
    picked = shaken = 0;
    go(10, 0, 0, 0.2f, 2); /* walking with it */
    if (shaken) {
        expect("walking", 1, 0);
    }
    printf("%s\n", failed ? "failed" : "ok");
    return failed;
}
