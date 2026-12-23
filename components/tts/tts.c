#include "tts.h"

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "picoapi.h"
#include "picoapid.h"
#include "port.h"

/* The engine takes one fixed 1,000,000-byte block (PICOCTRL_DEFAULT_ENGINE_SIZE)
 * plus a few KB for the resource lists. */
#define WORK_SIZE (PICOCTRL_DEFAULT_ENGINE_SIZE + 24 * 1024)
#define IO_SIZE   8192
#define STEP      128 /* most samples pico_getData() returns at once */

/* Voice image, made by fetch_voice.py: this header, then the text analysis (TA)
 * and signal generation (SG) files. 20 bytes put both payloads on 8-byte
 * boundaries. */
#define VOICE_MAGIC "LVOICE1"
typedef struct {
    char magic[8];
    uint32_t ta_size;
    uint32_t sg_size;
    uint32_t crc; /* of everything after the header */
} voice_header_t;
_Static_assert(sizeof(voice_header_t) == 20, "header layout");
#define VOICE_MAX_PART (4u * 1024 * 1024)

struct tts {
    void *work;
    const uint8_t *voice;
    void *voice_ram;     /* set when the voice came from a file */
    uint32_t map;        /* set when it came from a partition */
    pico_System system;
    pico_Resource ta, sg;
    pico_Engine engine;
    char script[TTS_MAX_TEXT + 64]; /* cleaning never makes text longer */
    int16_t block[TTS_BLOCK + STEP]; /* Pico needs room for a whole step each time */
};

const char *tts_result_name(tts_result_t result)
{
    static const char *const names[] = {
        "ok", "stopped", "bad argument", "bad text", "voice not found",
        "voice damaged", "out of memory", "engine error",
    };
    return (unsigned)result < sizeof(names) / sizeof(names[0]) ? names[result] : "?";
}

/* ---- Voice ---- */

static bool header_ok(const voice_header_t *h, size_t available)
{
    return memcmp(h->magic, VOICE_MAGIC, sizeof(h->magic)) == 0 &&
           h->ta_size <= VOICE_MAX_PART && h->sg_size <= VOICE_MAX_PART &&
           sizeof(*h) + h->ta_size + h->sg_size <= available;
}

static bool read_all(int fd, uint8_t *dst, size_t size)
{
    /* SD transfers need a buffer in internal RAM. Without one the driver copes,
     * only slower. */
    uint8_t *io = tts_port_alloc_io(IO_SIZE);
    size_t done = 0;
    while (done < size) {
        size_t want = size - done < IO_SIZE ? size - done : IO_SIZE;
        ssize_t got = read(fd, io ? io : dst + done, want);
        if (got <= 0) {
            break;
        }
        if (io) {
            memcpy(dst + done, io, got);
        }
        done += got;
    }
    tts_port_free_io(io);
    return done == size;
}

static tts_result_t load_file(tts_t *tts, const char *path)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        return TTS_ERR_NO_VOICE;
    }
    voice_header_t h;
    tts_result_t result = TTS_ERR_BAD_VOICE;
    if (read(fd, &h, sizeof(h)) == sizeof(h) && header_ok(&h, SIZE_MAX)) {
        size_t body = h.ta_size + h.sg_size;
        uint8_t *ram = tts_port_alloc(sizeof(h) + body);
        if (!ram) {
            result = TTS_ERR_NO_MEM;
        } else {
            tts->voice_ram = ram;
            tts->voice = ram;
            memcpy(ram, &h, sizeof(h));
            if (read_all(fd, ram + sizeof(h), body)) {
                result = TTS_OK;
            }
        }
    }
    close(fd);
    return result;
}

static tts_result_t load_voice(tts_t *tts, tts_voice_source_t source, const char *name)
{
    if (source == TTS_VOICE_FILE) {
        tts_result_t result = load_file(tts, name);
        if (result != TTS_OK) {
            return result;
        }
    } else {
        size_t size = 0;
        tts->voice = tts_port_map(name, &size, &tts->map);
        if (!tts->voice) {
            return TTS_ERR_NO_VOICE;
        }
        if (size < sizeof(voice_header_t) || !header_ok((const voice_header_t *)tts->voice, size)) {
            return TTS_ERR_BAD_VOICE;
        }
    }
    /* Pico follows offsets inside the data without checking them, so damaged data
     * could crash it. */
    const voice_header_t *h = (const voice_header_t *)tts->voice;
    return tts_port_crc32(h + 1, h->ta_size + h->sg_size) == h->crc ? TTS_OK : TTS_ERR_BAD_VOICE;
}

/* ---- Open and close ---- */

static bool start_engine(tts_t *tts)
{
    static const pico_Char voice[] = "Pip";
    const voice_header_t *h = (const voice_header_t *)tts->voice;
    const uint8_t *ta = (const uint8_t *)(h + 1);
    pico_Retstring ta_name, sg_name;

    return pico_initialize(tts->work, WORK_SIZE, &tts->system) == PICO_OK &&
           picorsrc_loadResourceFromMemory(tts->system->rm, ta, h->ta_size,
                                           (picorsrc_Resource *)&tts->ta) == PICO_OK &&
           picorsrc_loadResourceFromMemory(tts->system->rm, ta + h->ta_size, h->sg_size,
                                           (picorsrc_Resource *)&tts->sg) == PICO_OK &&
           pico_getResourceName(tts->system, tts->ta, ta_name) == PICO_OK &&
           pico_getResourceName(tts->system, tts->sg, sg_name) == PICO_OK &&
           pico_createVoiceDefinition(tts->system, voice) == PICO_OK &&
           pico_addResourceToVoiceDefinition(tts->system, voice, (pico_Char *)ta_name) == PICO_OK &&
           pico_addResourceToVoiceDefinition(tts->system, voice, (pico_Char *)sg_name) == PICO_OK &&
           pico_newEngine(tts->system, voice, &tts->engine) == PICO_OK;
}

tts_result_t tts_open(tts_voice_source_t source, const char *name, tts_t **out)
{
    if (!out) {
        return TTS_ERR_ARG;
    }
    *out = NULL;
    if (!name || (source != TTS_VOICE_PARTITION && source != TTS_VOICE_FILE)) {
        return TTS_ERR_ARG;
    }
    tts_t *tts = tts_port_alloc(sizeof(*tts));
    if (!tts) {
        return TTS_ERR_NO_MEM;
    }
    memset(tts, 0, sizeof(*tts));
    tts_result_t result = load_voice(tts, source, name);
    if (result == TTS_OK) {
        tts->work = tts_port_alloc(WORK_SIZE);
        if (!tts->work) {
            result = TTS_ERR_NO_MEM;
        } else if (!start_engine(tts)) {
            result = TTS_ERR_ENGINE;
        }
    }
    if (result != TTS_OK) {
        tts_close(tts);
        return result;
    }
    *out = tts;
    return TTS_OK;
}

void tts_close(tts_t *tts)
{
    if (!tts) {
        return;
    }
    /* Everything Pico allocates lives inside `work`; this order only keeps its
     * own bookkeeping valid until the end. */
    if (tts->engine) {
        pico_disposeEngine(tts->system, &tts->engine);
    }
    if (tts->system) {
        pico_terminate(&tts->system);
    }
    tts_port_free(tts->work);
    if (tts->voice_ram) {
        tts_port_free(tts->voice_ram);
    } else if (tts->voice) {
        tts_port_unmap(tts->map);
    }
    tts_port_free(tts);
}

/* ---- Text ---- */

/* Decode one UTF-8 character and move *p past it. Malformed input gives 0. */
static uint32_t next_char(const uint8_t **p)
{
    const uint8_t *s = *p;
    int more = s[0] < 0x80 ? 0 : (s[0] >> 5) == 6 ? 1 : (s[0] >> 4) == 14 ? 2 : (s[0] >> 3) == 30 ? 3 : -1;
    static const uint8_t mask[] = {0x7F, 0x1F, 0x0F, 0x07};
    static const uint32_t least[] = {0, 0x80, 0x800, 0x10000};
    *p = s + 1;
    if (more < 0) {
        return 0;
    }
    uint32_t c = s[0] & mask[more];
    for (int i = 1; i <= more; i++) {
        if ((s[i] & 0xC0) != 0x80) {
            return 0;
        }
        c = c << 6 | (s[i] & 0x3F);
    }
    *p = s + 1 + more;
    return c >= least[more] ? c : 0;
}

/* What to speak for a character: only plain letters, digits and the punctuation
 * below ever reach Pico. Its tags start with '<', and some of them open files,
 * so this list decides what is safe. */
static const char *spoken(uint32_t c, char one[2])
{
    static const char latin1[] = /* U+00C0 to U+00FF without accents */
        "AAAAAAACEEEEIIIIDNOOOOO OUUUUYTsaaaaaaaceeeeiiiidnooooo ouuuuyty";
    one[1] = '\0';
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
        (c > ' ' && c < 0x7F && strchr(".,;:!?'\"()-&%$+=/@", (int)c))) {
        one[0] = (char)c;
        return one;
    }
    if (c >= 0xC0 && c <= 0xFF) {
        one[0] = latin1[c - 0xC0];
        return one;
    }
    switch (c) {
    case 0x2018: case 0x2019: return "'";
    case 0x201C: case 0x201D: return "\"";
    case 0x2013: case 0x2014: return ", ";
    case 0x2026: return "...";
    default: return " ";
    }
}

/* Append the cleaned text at `out`. False if there is nothing to say. */
static bool clean(char *out, const char *text)
{
    bool speakable = false;
    char last = ' ';
    const uint8_t *p = (const uint8_t *)text;
    while (*p) {
        char one[2];
        for (const char *s = spoken(next_char(&p), one); *s; s++) {
            if (*s == ' ' && last == ' ') {
                continue;
            }
            *out++ = last = *s;
            speakable |= (*s >= '0' && *s <= '9') || ((*s | 0x20) >= 'a' && (*s | 0x20) <= 'z');
        }
    }
    *out = '\0';
    return speakable;
}

/* ---- Speak ---- */

static tts_result_t run(tts_t *tts, tts_pcm_cb_t on_pcm, void *ctx)
{
    const pico_Char *text = (const pico_Char *)tts->script;
    size_t left = strlen(tts->script) + 1; /* the terminator tells Pico to finish */
    size_t held = 0;

    for (;;) {
        pico_Int16 put = 0;
        if (left && pico_putTextUtf8(tts->engine, text, (pico_Int16)left, &put) != PICO_OK) {
            return TTS_ERR_ENGINE;
        }
        text += put;
        left -= put;

        pico_Status status;
        do {
            pico_Int16 bytes = 0, type = 0;
            status = pico_getData(tts->engine, tts->block + held, STEP * sizeof(int16_t), &bytes, &type);
            if (status != PICO_STEP_BUSY && status != PICO_STEP_IDLE) {
                return TTS_ERR_ENGINE;
            }
            held += bytes / sizeof(int16_t);
            if (held >= TTS_BLOCK) {
                if (!on_pcm(tts->block, TTS_BLOCK, ctx)) {
                    return TTS_STOPPED;
                }
                held -= TTS_BLOCK;
                memmove(tts->block, tts->block + TTS_BLOCK, held * sizeof(int16_t));
            }
        } while (status == PICO_STEP_BUSY);

        if (!left) {
            break;
        }
        if (!put) {
            return TTS_ERR_ENGINE; /* idle, yet not taking text */
        }
    }
    return held && !on_pcm(tts->block, held, ctx) ? TTS_STOPPED : TTS_OK;
}

tts_result_t tts_speak(tts_t *tts, const char *text, int pitch, int speed,
                       tts_pcm_cb_t on_pcm, void *ctx)
{
    if (!tts || !text || !on_pcm || pitch < 50 || pitch > 200 || speed < 50 || speed > 200) {
        return TTS_ERR_ARG;
    }
    if (strnlen(text, TTS_MAX_TEXT + 1) > TTS_MAX_TEXT) {
        return TTS_ERR_TEXT;
    }
    int n = snprintf(tts->script, sizeof(tts->script), "<pitch level=\"%d\"><speed level=\"%d\">", pitch, speed);
    if (!clean(tts->script + n, text)) {
        return TTS_ERR_TEXT;
    }
    /* Drop anything left from a sentence that was stopped or failed. */
    if (pico_resetEngine(tts->engine, PICO_RESET_FULL) != PICO_OK) {
        return TTS_ERR_ENGINE;
    }
    return run(tts, on_pcm, ctx);
}
