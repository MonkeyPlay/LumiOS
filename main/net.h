#pragma once

#include <stdbool.h>
#include <stddef.h>

/* Wi-Fi, and the settings that tools/wifi.sh sends over the USB cable. */

/* Join the network in the background. False if it was not set up. */
bool net_start(void);

/* Before deep sleep. */
void net_stop(void);

/* Whether Pip is on the network; wait until it is. */
bool net_up(void);
void net_wait(void);

/* Read a setting: name, password, token and cert (for the relay), key (for Claude). */
bool net_get(const char *name, char *out, size_t size);

/* Store the settings in the JSON object and restart; {} removes all. Wipes `json`. */
void net_set_up(char *json);
