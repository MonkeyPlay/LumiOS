#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Asks Claude directly, without a computer. Needs a key in Pip's settings, which someone with
 * the toy and a cable could read: use one of its own, with a low spending limit. */

/* Gets the answer to question `id`, or text = NULL. Runs on another task. */
typedef void (*claude_answer_cb_t)(uint32_t id, char *text, const char *mood);

/* Call after net_start(). False if there is no key. */
bool claude_start(claude_answer_cb_t on_answer);

/* On the network, and the key was not refused. */
bool claude_ready(void);

/* Connect ahead of a question, because that takes a while. Sends no words. */
void claude_wake(void);

/* Send a request body to the Messages API. */
bool claude_ask(uint32_t id, const char *body);
