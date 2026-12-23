#pragma once

#include <stdbool.h>
#include <stddef.h>

/* The way to the relay on the home network: Wi-Fi, then one encrypted connection that stays
 * open. The relay calls out on the network, so its address may change. Pip only accepts the
 * certificate it was given with the Wi-Fi password, over the USB cable (tools/wifi.sh). */

/* Start in the background, if Wi-Fi was set up. on_line gets every line from the relay, on
 * another task. */
void link_start(void (*on_line)(char *line));

/* Whether the relay is connected. */
bool link_up(void);

/* Send one line, without its end. Returns false if there is no connection. */
bool link_send(const char *line);

/* Store {"name","password","token","cert"} and restart; {} removes them. Wipes `json`. */
void link_set_up(char *json);
