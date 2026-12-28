#include "nap.h"

nap_stage_t nap_step(nap_t *n, uint32_t now, bool in_use, bool plugged)
{
    if (in_use) {
        n->used = now;
    }
    if (plugged) {
        n->plugged = now;
    }
    if (in_use || plugged) {
        n->told = false;
    }
    uint32_t idle = now - n->used, unplugged = now - n->plugged;
    uint32_t alone = idle < unplugged ? idle : unplugged;
    if (alone >= NAP_DARK_MS && !n->told) {
        n->told = true;
        return NAP_GOODBYE;
    }
    return alone >= NAP_DEEP_MS ? NAP_DEEP : alone >= NAP_DARK_MS ? NAP_DARK : idle >= NAP_DIM_MS ? NAP_DIM : NAP_BRIGHT;
}
