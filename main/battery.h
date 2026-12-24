#pragma once

#include <stdbool.h>

/* Decides when Pip should say that its battery is low. No hardware here, see power.c. */
typedef struct {
    int warned; /* the lowest level already told, 0 for none */
} battery_t;

/* 5, 10 or 15 percent when that little is left, otherwise 0. */
int battery_level(int percent, int millivolts);

/* True once for each of 15, 10 and 5 percent. Plugging in starts it over. */
bool battery_warn(battery_t *b, bool plugged_in, int percent, int millivolts);
