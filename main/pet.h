#pragma once

#include "lvgl.h"

typedef enum {
    PET_ASLEEP,
    PET_PEEKING,   /* one eye open: a tap */
    PET_YAWNING,   /* waking from a nap; takes PET_YAWN_MS */
    PET_LISTENING, /* microphone is live */
    PET_THINKING,
    PET_SPEAKING,
    PET_SURPRISED,
    PET_LOVE, /* hearts for eyes; can speak at the same time */
} pet_state_t;

#define PET_YAWN_MS 1900

/* A pet. To add one, implement this in pets/ and point main.c at it.
 * Every function must be called with the display lock held (LVGL callbacks
 * already hold it). */
typedef struct {
    const char *name;
    /* Build the pet inside `parent` and start its idle animation. */
    void (*create)(lv_obj_t *parent);
    void (*set_state)(pet_state_t state);
    /* Mouth opening while speaking, 0 (closed) to 100. */
    void (*set_mouth)(int percent);
    /* While listening: attentive and nearly still, as drawing slows the recogniser down. It
     * must still show that the microphone is live. No effect in other states. */
    void (*set_still)(bool still);
    /* What the battery display shows; -1 percent without a battery. */
    void (*set_battery)(int percent, bool charging, bool low);
} pet_t;

extern const pet_t pet_pip;
