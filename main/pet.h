#pragma once

#include "lvgl.h"

/* A pet. To add one, implement this in pets/ and point main.c at it.
 * Callbacks run with the display lock held, so they may call LVGL directly. */
typedef struct {
    const char *name;
    /* Build the pet inside `parent`, start its idle animation, return its root object. */
    lv_obj_t *(*create)(lv_obj_t *parent);
    /* React to a tap. `root` is the object create() returned. */
    void (*on_tap)(lv_obj_t *root);
} pet_t;

extern const pet_t pet_lumi;
