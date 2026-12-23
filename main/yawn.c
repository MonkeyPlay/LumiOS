/* A breath in, then "haaaoh": a buzz and some breath through three resonances, which move
 * from an open mouth to a closing one while the pitch rises and sinks. */
#include "yawn.h"

#include <math.h>

#define RATE 16000.0f
#define PI2  6.2831853f

typedef struct {
    float at;                /* seconds */
    float voice, breath;     /* loudness */
    float pitch, f1, f2, f3; /* Hz */
} point_t;

static const point_t s_points[] = {
    {0.00f, 0.00f, 0.00f, 330, 650, 1500, 3300},
    {0.18f, 0.00f, 0.30f, 330, 750, 1700, 3400}, /* in */
    {0.42f, 0.00f, 0.12f, 350, 900, 1700, 3400},
    {0.60f, 0.70f, 0.14f, 400, 1050, 1650, 3400}, /* haaa */
    {0.90f, 1.00f, 0.08f, 455, 1050, 1600, 3400},
    {1.25f, 0.75f, 0.08f, 360, 850, 1350, 3300},
    {1.55f, 0.32f, 0.10f, 265, 560, 1050, 3200}, /* oh */
    {1.74f, 0.00f, 0.00f, 225, 450, 950, 3200},
    {9.00f, 0.00f, 0.00f, 225, 450, 950, 3200},
};

void yawn_next(yawn_t *y, int16_t *pcm)
{
    static const float width[3] = {110, 150, 260}, share[3] = {1.0f, 0.55f, 0.22f};
    float t = y->at / RATE;
    const point_t *p = s_points;
    while (t >= p[1].at) {
        p++;
    }
    float k = (t - p->at) / (p[1].at - p->at), step = YAWN_BLOCK / RATE / (p[1].at - p->at);
    float f[3] = {p->f1 + (p[1].f1 - p->f1) * k, p->f2 + (p[1].f2 - p->f2) * k, p->f3 + (p[1].f3 - p->f3) * k};
    float b[3], c[3], g[3];
    for (int i = 0; i < 3; i++) {
        float r = expf(-PI2 / 2 * width[i] / RATE);
        b[i] = 2 * r * cosf(PI2 * f[i] / RATE);
        c[i] = -r * r;
        g[i] = share[i] * (1 - r) * 2;
    }
    float wobble = 1 + 0.012f * sinf(PI2 * 5.2f * t);
    for (int n = 0; n < YAWN_BLOCK; n++) {
        float now = fminf(k + step * n / YAWN_BLOCK, 1);
        float voice = p->voice + (p[1].voice - p->voice) * now;
        float breath = p->breath + (p[1].breath - p->breath) * now;
        y->phase += (p->pitch + (p[1].pitch - p->pitch) * now) * wobble / RATE;
        y->phase -= floorf(y->phase);
        /* A soft pulse: opens slowly, closes faster. */
        float pulse = y->phase < 0.6f ? 0.5f - 0.5f * cosf(PI2 / 2 * y->phase / 0.6f)
                    : y->phase < 0.85f ? cosf(PI2 / 4 * (y->phase - 0.6f) / 0.25f) : 0;
        float buzz = pulse - y->tilt; /* its slope is what is heard */
        y->tilt = pulse;
        y->noise = y->noise * 1664525u + 1013904223u;
        float in = buzz * 6 * voice + ((int32_t)y->noise / 2147483648.0f) * breath;
        float out = 0;
        for (int i = 0; i < 3; i++) {
            float v = g[i] * in + b[i] * y->y1[i] + c[i] * y->y2[i];
            y->y2[i] = y->y1[i];
            y->y1[i] = v;
            out += i == 1 ? -v : v;
        }
        pcm[n] = (int16_t)(tanhf(out) * 20000);
    }
    y->at += YAWN_BLOCK;
}
