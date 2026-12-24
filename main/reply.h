#pragma once

#include <stdbool.h>
#include <stddef.h>

/* Turn what Claude wrote into something Pip can say, in place and at most `max` characters,
 * or reject it. The same rules as check_reply() in relay/relay.py. */
bool reply_clean(char *text, size_t max);
