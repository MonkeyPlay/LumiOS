#pragma once

#include <stdbool.h>

#include "sdkconfig.h"

/* Short sounds in Pip's voice, ready to play at once: the voice itself needs a second to
 * start, and it cannot speak while the recogniser works. */
typedef enum {
    SOUND_WHOA,    /* shaken */
    SOUND_WAITING, /* the first of several, see sound_waiting() */
    SOUND_HMM = 100, /* picked up; the only one that is a recording */
} sound_t;

/* Call once, after voice_init(). Makes the sounds, or reads them from the memory card if it
 * made them before. Without memory for one, Pip just leaves it out. */
void sounds_init(void);

/* Start a sound and return. Ignored while another one plays. */
void sound(sound_t which);

/* The child has finished talking: "Aha!" and the like, a different one each time. */
void sound_waiting(void);

/* If *text begins with an opening that is ready, start it, move *text to what follows and
 * return true. on_level (optional) gets its loudness, to move the mouth. */
bool sound_opener(const char **text, void (*on_level)(int percent));

/* Before anything else is played or recorded. */
void sound_wait(void);
