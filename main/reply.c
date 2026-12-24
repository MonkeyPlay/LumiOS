#include "reply.h"

#include <ctype.h>
#include <string.h>
#include <strings.h>

/* The next character of UTF-8 text; 0xFFFD for a broken one. */
static unsigned next_char(const unsigned char **p)
{
    unsigned c = *(*p)++;
    int more = c < 0x80 ? 0 : c >> 5 == 6 ? 1 : c >> 4 == 14 ? 2 : c >> 3 == 30 ? 3 : -1;
    if (more < 0) {
        return 0xFFFD;
    }
    c &= more == 0 ? 0x7F : 0x3F >> more;
    for (; more; more--) {
        if (**p >> 6 != 2) {
            return 0xFFFD;
        }
        c = c << 6 | (*(*p)++ & 0x3F);
    }
    return c;
}

/* Plain letters for typographic marks and accents; "" for what cannot be spoken. */
static const char *plain(unsigned c)
{
    /* U+00C0 to U+00FF; a space means nothing */
    static const char letters[] = "AAAAAA CEEEEIIII NOOOOO  UUUUY  aaaaaa ceeeeiiii nooooo  uuuuy y";
    static char one[2];
    switch (c) {
    case 0x2018: case 0x2019: return "'";
    case 0x201C: case 0x201D: return "\"";
    case 0x2013: case 0x2014: return ", ";
    case 0x2026: return "...";
    case 0xA0: return " ";
    }
    one[0] = c < 0x80 ? c : c >= 0xC0 && c <= 0xFF && letters[c - 0xC0] != ' ' ? letters[c - 0xC0] : '\0';
    return one;
}

bool reply_clean(char *text, size_t max)
{
    const unsigned char *in = (const unsigned char *)text;
    char *out = text;
    bool gap = false, word = false;
    while (*in) {
        const char *add = plain(next_char(&in)); /* never longer than its UTF-8 form */
        for (; *add; add++) {
            if (isspace((unsigned char)*add)) {
                gap = out > text;
                continue;
            }
            if ((unsigned char)*add < 0x20 || *add == 0x7F) {
                continue;
            }
            if (strchr("<>{}[]\\|`", *add)) {
                return false;
            }
            if (gap) {
                *out++ = ' ';
                gap = false;
            }
            word = word || isalnum((unsigned char)*add);
            *out++ = *add;
        }
    }
    *out = '\0';
    if (!word || strcasestr(text, "http:") || strcasestr(text, "https:") || strcasestr(text, "www.")) {
        return false;
    }
    if ((size_t)(out - text) > max) { /* up to the last whole sentence */
        size_t end = max;
        while (end && !strchr(".!?", text[end - 1])) {
            end--;
        }
        text[end] = '\0';
        return end > 0;
    }
    return true;
}
