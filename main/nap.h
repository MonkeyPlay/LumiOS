#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "sdkconfig.h"

/* Decides when the screen fades and when Pip naps. No hardware here. */
#define NAP_DIM_MS  30000 /* the screen fades after this long without use */
#if CONFIG_LUMIOS_NAP_TEST
#define NAP_DARK_MS 32000
#define NAP_DEEP_MS 45000
#else
#define NAP_DARK_MS (3 * 60000)  /* the screen goes off; only on battery */
#define NAP_DEEP_MS (10 * 60000) /* nearly everything goes off; only on battery */
#endif

typedef enum {
    NAP_BRIGHT,
    NAP_DIM,
    NAP_GOODBYE, /* once, when it is time for NAP_DARK: Pip says that it takes a nap */
    NAP_DARK,
    NAP_DEEP,
} nap_stage_t;

typedef struct {
    uint32_t used, plugged; /* the last time, ms */
    bool told;
} nap_t;

nap_stage_t nap_step(nap_t *n, uint32_t now, bool in_use, bool plugged);
