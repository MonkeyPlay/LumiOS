#include "sounds.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "audio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "hmm.h"
#include "openers.h"
#include "voice.h"

#define SPEED     80                   /* percent of Pip's normal speed */
#define WAITINGS  3
#define LONGEST   (AUDIO_RATE * 2)
#define QUIET     200                  /* silence before and after the sound is cut off */
#define AFTER     (AUDIO_RATE / 20)
#define DIR       "/sdcard/pip"
#define VERSION   2                    /* raise it when the voice itself changes */
#if CONFIG_LUMIOS_VOICE_ITO
#define VOICE     "ito"
#else
#define VOICE     "pico"
#endif

static const char *TAG = "sounds";

typedef struct { int16_t *pcm; size_t size; } take_t;

/* Recorded, not made by the voice: it stays in the program and is always ready. */
static const take_t s_picked_up = {(int16_t *)s_hmm, sizeof(s_hmm) / sizeof(s_hmm[0])};

/* These are kept in PSRAM. */
static struct {
    const char *text;
    int volume; /* percent of normal speech */
    take_t take;
} s_sounds[] = {
    [SOUND_WHOA] = {"Whoa!", 100},
    /* Played before the words are known, so these must not agree to anything. */
    [SOUND_WAITING] = {"Aha!", 50},
    {"Okay let's see.", 50},
    {"I see.", 50},
};
#define SOUNDS (sizeof(s_sounds) / sizeof(s_sounds[0]))
_Static_assert(SOUNDS == SOUND_WAITING + WAITINGS, "the waiting sounds come last");

/* The openings stay on the memory card, as together they would take the memory the voice
 * needs. Reading one takes about 30 ms. */
static take_t s_opener; /* room for the longest */
#if CONFIG_LUMIOS_CHAT
static const char *const s_openers[] = {OPENERS};
#define OPENER_COUNT (sizeof(s_openers) / sizeof(s_openers[0]))
#endif

static struct {
    const int16_t *pcm;
    size_t size;
    void (*on_level)(int);
} s_now;
static bool s_sounding;
static SemaphoreHandle_t s_start, s_end;

static void keep(const int16_t *pcm, size_t count, void *ctx)
{
    take_t *t = ctx;
    for (size_t k = 0; k < count && t->size < LONGEST; k++) {
        if (t->size || abs(pcm[k]) > QUIET) {
            t->pcm[t->size++] = pcm[k];
        }
    }
}

static const char *path_of(const char *text, char *path, size_t size)
{
    char name[80];
    snprintf(name, sizeof(name), "%s %d %d %s", VOICE, VERSION, SPEED, text);
    snprintf(path, size, DIR "/%08lx.pcm", (unsigned long)esp_rom_crc32_le(0, (const uint8_t *)name, strlen(name)));
    return path;
}

/* Made by Pip's voice from fixed words: nothing that was heard is ever stored. */
static bool load(const char *text, take_t *t)
{
    char path[40];
    uint32_t crc = 0;
    t->size = 0;
    FILE *f = fopen(path_of(text, path, sizeof(path)), "rb");
    if (!f) {
        return false;
    }
    size_t n = fread(&crc, sizeof(crc), 1, f) == 1 ? fread(t->pcm, sizeof(int16_t), LONGEST, f) : 0;
    fclose(f);
    if (esp_rom_crc32_le(0, (const uint8_t *)t->pcm, n * sizeof(int16_t)) == crc) {
        t->size = n;
    }
    return t->size;
}

static void store(const char *text, const take_t *t)
{
    char path[40];
    uint32_t crc = esp_rom_crc32_le(0, (const uint8_t *)t->pcm, t->size * sizeof(int16_t));
    FILE *f = fopen(path_of(text, path, sizeof(path)), "wb");
    if (f) {
        fwrite(&crc, sizeof(crc), 1, f);
        fwrite(t->pcm, sizeof(int16_t), t->size, f);
        fclose(f);
    }
}

/* `t` has room for the longest sound. */
static bool get(const char *text, take_t *t)
{
    bool loaded = load(text, t);
    if (!loaded) {
        t->size = 0;
        const char *result = voice_say(text, keep, t);
        while (t->size && abs(t->pcm[t->size - 1]) <= QUIET) {
            t->size--;
        }
        if (strcmp(result, "ok") || !t->size) {
            ESP_LOGW(TAG, "\"%s\": %s", text, result);
            t->size = 0;
            return false;
        }
        for (int i = 0; i < AFTER && t->size < LONGEST; i++) {
            t->pcm[t->size++] = 0;
        }
        store(text, t);
    }
    ESP_LOGI(TAG, "\"%s\" %s, %u ms", text, loaded ? "read" : "made", (unsigned)(t->size * 1000 / AUDIO_RATE));
    return true;
}

static void play_task(void *arg)
{
    while (true) {
        xSemaphoreTake(s_start, portMAX_DELAY);
        audio_play(s_now.pcm, s_now.size, s_now.on_level);
        xSemaphoreGive(s_end);
    }
}

void sounds_init(void)
{
    s_start = xSemaphoreCreateBinary();
    s_end = xSemaphoreCreateBinary();
    s_opener.pcm = heap_caps_malloc(LONGEST * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (!s_start || !s_end || !s_opener.pcm ||
        xTaskCreatePinnedToCoreWithCaps(play_task, "sound", 6144, NULL, 12, NULL, 1, MALLOC_CAP_SPIRAM) != pdPASS) {
        s_opener.pcm = NULL;
        return;
    }
    mkdir(DIR, 0777);
    voice_speed(SPEED);
    voice_live(false);
    for (int i = 0; i < SOUNDS; i++) {
        take_t *t = &s_sounds[i].take;
        if (get(s_sounds[i].text, &s_opener) && (t->pcm = heap_caps_malloc(s_opener.size * sizeof(int16_t), MALLOC_CAP_SPIRAM))) {
            t->size = s_opener.size;
            for (size_t k = 0; k < t->size; k++) {
                t->pcm[k] = s_opener.pcm[k] * s_sounds[i].volume / 100;
            }
        }
    }
#if CONFIG_LUMIOS_CHAT
    for (int i = 0; i < OPENER_COUNT; i++) {
        get(s_openers[i], &s_opener);
    }
#endif
    voice_live(true);
    voice_speed(100);
}

static void start(const take_t *t, void (*on_level)(int))
{
    if (s_opener.pcm && t->size && !s_sounding) { /* without it there is no task */
        s_sounding = true;
        s_now.pcm = t->pcm;
        s_now.size = t->size;
        s_now.on_level = on_level;
        xSemaphoreGive(s_start);
    }
}

void sound(sound_t which)
{
    start(which == SOUND_HMM ? &s_picked_up : &s_sounds[which].take, NULL);
}

void sound_waiting(void)
{
    static unsigned turn;
    sound(SOUND_WAITING + turn++ % WAITINGS);
}

bool sound_opener(const char **text, void (*on_level)(int percent))
{
#if CONFIG_LUMIOS_CHAT
    for (int i = 0; i < OPENER_COUNT; i++) {
        size_t n = strlen(s_openers[i]);
        const char *rest = *text + n;
        if (s_opener.pcm && !strncmp(*text, s_openers[i], n) && (*rest == ' ' || *rest == '\0')) {
            sound_wait(); /* it could be the last opening, still playing */
            if (!load(s_openers[i], &s_opener)) {
                return false;
            }
            start(&s_opener, on_level);
            *text = rest + strspn(rest, " ");
            return true;
        }
    }
#endif
    return false;
}

void sound_wait(void)
{
    if (s_sounding) {
        xSemaphoreTake(s_end, portMAX_DELAY);
        s_sounding = false;
    }
}
