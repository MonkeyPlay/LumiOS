/* cc -Wall -Wextra -fsanitize=address,undefined -Imain main/reply.c main/host_test/reply_test.c -o /tmp/t && /tmp/t */
#include "reply.h"

#include <stdio.h>
#include <string.h>

static int failed;

static void check(const char *in, const char *want)
{
    char text[1000];
    strcpy(text, in);
    bool ok = reply_clean(text, 240);
    if (ok != (want != NULL) || (ok && strcmp(text, want))) {
        printf("FAILED: %.60s -> %s\n", in, ok ? text : "(rejected)");
        failed++;
    }
}

int main(void)
{
    check(" I\u2019m  sleepy\u2026 \U0001F634", "I'm sleepy...");
    check("Ooh \u2014 a caf\u00e9!\nYum", "Ooh , a cafe! Yum");
    check("\u201CHi\u201D", "\"Hi\"");
    check("broken \xE2\x80", "broken");
    check("broken \xFFx", "broken x");
    check("", NULL);
    check("  \U0001F634 ", NULL);
    check("...", NULL);
    check("see http://x.y", NULL);
    check("see WWW.x.y", NULL);
    check("<pitch level=9>hi", NULL);
    check("a `b`", NULL);
    char text[1000] = "One sentence. ";
    for (int i = 0; i < 80; i++) {
        strcat(text, "word ");
    }
    check(text, "One sentence.");
    check(text + 14, NULL);
    printf("%s\n", failed ? "failed" : "ok");
    return failed;
}
