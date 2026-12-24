#pragma once

#include <stdbool.h>
#include <stddef.h>

/* Conversation with Claude: directly if Pip was given a key, otherwise through the relay on a
 * computer (tools/chat.sh), over the home network or, in developer builds, the USB cable.
 * Only text is sent. */
#define CHAT_TEXT_MAX 241

/* Asked instead of what was heard, to make Pip go on by itself. relay/pip.txt explains it. */
#define CHAT_QUIET "(The child is quiet.)"

typedef enum { CHAT_OK, CHAT_CANCELLED, CHAT_FAILED } chat_result_t;

typedef struct {
    char text[CHAT_TEXT_MAX];
    bool surprised;
} chat_reply_t;

/* on_say (optional) gets text from `chat.sh --say`, as if it had been heard. */
void chat_start(void (*on_say)(const char *text));

/* Whether a question can be answered: the key or the relay is there, and the network. */
bool chat_online(void);

/* A question is coming: get the connection ready. */
void chat_wake(void);

/* Send what was heard, with the last few turns, and wait for the answer. `meanwhile` is
 * called once, after sending. */
chat_result_t chat_ask(const char *heard, volatile bool *cancel, chat_reply_t *reply, void (*meanwhile)(void));

/* Wipe the remembered turns if the child has been away for a while. */
void chat_tidy(void);
