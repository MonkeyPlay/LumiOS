#pragma once

#include <stdbool.h>

/* The power chip (AXP2101). It charges the battery by itself; this only reads it. */
void power_start(void);

typedef struct {
    bool usb, battery, charging;
    int percent, millivolts;
} power_t;

/* False if the chip does not answer. */
bool power_read(power_t *p);

/* Read the battery. True if Pip should now ask to be plugged in. */
bool power_low(void);
