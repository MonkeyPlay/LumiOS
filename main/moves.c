#include "moves.h"

#include <math.h>
#include <string.h>

#define SMOOTH      0.12f /* follows a new position in about 0.2 s */
#define STILL       0.05f /* g; less than this is no movement */
#define STILL_FOR   (2 * MOVES_HZ)
#define LIFTED      15    /* this many recent values with movement: more than a knock */
#define TILTED      0.93f /* cosine of 21 degrees */
#define STRONG      0.8f  /* g; a strong swing */
#define SWINGS      3
#define SWING_GAP   (MOVES_HZ / 2) /* swings further apart do not belong together */

static float length(const float *v)
{
    return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

move_t moves_push(moves_t *m, float x, float y, float z)
{
    const float in[3] = {x, y, z};
    if (!m->started) {
        memcpy(m->now, in, sizeof(in));
        m->started = true;
    }
    float diff[3];
    for (int i = 0; i < 3; i++) {
        diff[i] = in[i] - m->now[i];
        m->now[i] += diff[i] * SMOOTH;
    }
    m->change = length(diff);

    move_t move = MOVE_NONE;
    m->since++;
    if (m->since > SWING_GAP) {
        m->swings = 0;
    }
    if (m->change > STRONG && !m->high) {
        m->high = true;
        m->since = 0;
        if (++m->swings >= SWINGS) {
            m->swings = 0;
            m->resting = false;
            m->still = 0;
            move = MOVE_SHAKEN;
        }
    } else if (m->change < STRONG / 2) {
        m->high = false;
    }

    if (m->change < STILL) {
        m->still++;
        m->moving -= m->moving > 0;
    } else {
        m->still = 0;
        m->moving++;
    }
    if (m->still >= STILL_FOR) {
        m->resting = true;
        m->moving = 0;
        memcpy(m->rest, m->now, sizeof(m->rest));
    } else if (m->resting && move == MOVE_NONE) {
        float dot = m->now[0] * m->rest[0] + m->now[1] * m->rest[1] + m->now[2] * m->rest[2];
        float both = length(m->now) * length(m->rest);
        if (m->moving >= LIFTED || (both > 0.1f && dot / both < TILTED && m->moving > LIFTED / 3)) {
            m->resting = false;
            move = MOVE_PICKED_UP;
        }
    }
    return move;
}
