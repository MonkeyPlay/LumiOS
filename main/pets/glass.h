#pragma once

#include <stdbool.h>

#include "lvgl.h"

/* Makes the round screen look like domed glass. The window reflected at its top shows the
 * battery: six panes, used up from the thin end. Call everything with the display lock held. */

/* Call before the face is made, so that it lies on top. `fur` is the plain background. */
void glass_create(lv_obj_t *parent, uint32_t fur);

/* Percent, or -1 without a battery. */
void glass_set_battery(int percent, bool charging, bool low);

/* Whether the panes show, and whether they may move while charging. The glass always stays. */
void glass_show(bool panes, bool moving);
