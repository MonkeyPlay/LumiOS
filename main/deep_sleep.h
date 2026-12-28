#pragma once

#include <stdbool.h>

/* Call first at startup. True if Pip was in deep sleep and somebody woke it. */
bool deep_sleep_woken(void);

/* Switch nearly everything off; a touch starts Pip again. Does not return. Everything else
 * must have been shut down before. */
void deep_sleep(void) __attribute__((noreturn));
