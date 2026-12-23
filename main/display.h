#pragma once

#include "lvgl.h"

/* Start the screen and touch. Use instead of bsp_display_start(), which needs up to 47 KB
 * of internal RAM for each redraw and loses parts of the picture while speech runs. */
lv_display_t *display_start(void);
