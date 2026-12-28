#pragma once

#include "lvgl.h"

/* Start the screen and touch. Use instead of bsp_display_start(), which needs up to 47 KB
 * of internal RAM for each redraw and loses parts of the picture while speech runs. */
lv_display_t *display_start(void);

/* Switch the screen off or on; while it is off, nothing is drawn. Hold the display lock. */
void display_on(bool on);

/* Before deep sleep. Hold the display lock for good: only a restart brings it back. */
void display_shut_down(void);
