#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Tells from the motion sensor's values whether Pip was picked up or shaken. No ESP-IDF calls. */

#define MOVES_HZ 50 /* values per second it expects */

typedef enum { MOVE_NONE, MOVE_PICKED_UP, MOVE_SHAKEN } move_t;

typedef struct {
    float now[3], rest[3]; /* smoothed; and how Pip lay while at rest, in g */
    float change;          /* how far the last value was from the smoothed one, g */
    int still, moving;     /* values in a row; recent ones with movement */
    bool resting, high;
    int since, swings;     /* values since the last strong swing, and how many there were */
    bool started;
} moves_t;

/* Start with a zeroed moves_t. x, y, z in g. */
move_t moves_push(moves_t *m, float x, float y, float z);
