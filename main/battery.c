#include "battery.h"

/* The chip only estimates the percentage, so a low voltage counts too. */
#define LOW_MV   3500
#define EMPTY_MV 3350

int battery_level(int percent, int millivolts)
{
    return percent <= 5 || millivolts < EMPTY_MV ? 5 : percent <= 10 || millivolts < LOW_MV ? 10 : percent <= 15 ? 15 : 0;
}

bool battery_warn(battery_t *b, bool plugged_in, int percent, int millivolts)
{
    if (plugged_in) {
        b->warned = 0;
        return false;
    }
    int level = battery_level(percent, millivolts);
    if (!level || (b->warned && level >= b->warned)) {
        return false;
    }
    b->warned = level;
    return true;
}
