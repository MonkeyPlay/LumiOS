#pragma once

#include "moves.h"

/* Watch the motion sensor (QMI8658) in the background. `on_move` runs on another task. */
void motion_start(void (*on_move)(move_t move));

/* Before deep sleep: switches the sensor off. */
void motion_shut_down(void);
