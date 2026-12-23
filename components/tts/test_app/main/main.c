/* Measures components/tts on the board. Nothing is played: results are the
 * TTSTEST lines on the USB console, ending with "TTSTEST done". */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include "esp_heap_caps.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "tts.h"

#define STACK (TTS_STACK + 4096)
#define ROUNDS 20

typedef struct {
    int64_t start, first, first_loud, slowest, last;
    size_t samples;
    size_t stop_after;
    uint32_t crc;
    int peak;
} take_t;

static bool on_pcm(const int16_t *pcm, size_t count, void *ctx)
{
    take_t *t = ctx;
    int64_t now = esp_timer_get_time();
    if (!t->first) {
        t->first = now;
    } else if (now - t->last > t->slowest) {
        t->slowest = now - t->last;
    }
    for (size_t i = 0; i < count; i++) {
        int v = abs(pcm[i]);
        t->peak = v > t->peak ? v : t->peak;
    }
    if (!t->first_loud && t->peak > 1000) {
        t->first_loud = now;
    }
    t->samples += count;
    t->crc = esp_rom_crc32_le(t->crc, (const uint8_t *)pcm, count * sizeof(int16_t));
    t->last = esp_timer_get_time();
    return !t->stop_after || t->samples < t->stop_after;
}

static void memory(const char *when)
{
    printf("TTSTEST memory %-12s internal free %u, largest %u | PSRAM free %u, largest %u\n", when,
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
}

static void speak(tts_t *tts, const char *text, int pitch, int speed)
{
    take_t t = {.start = esp_timer_get_time()};
    tts_result_t r = tts_speak(tts, text, pitch, speed, on_pcm, &t);
    int total = (int)((esp_timer_get_time() - t.start) / 1000);
    int audio = (int)(t.samples * 1000 / TTS_RATE);
    printf("TTSTEST speak pitch %d speed %d: %s, first block %d ms, first sound %d ms, total %d ms, "
           "audio %d ms, ratio %d.%02d, slowest block %d ms, peak %d, crc %08" PRIx32 " | %s\n",
           pitch, speed, tts_result_name(r), (int)((t.first - t.start) / 1000),
           (int)((t.first_loud - t.start) / 1000), total, audio, audio ? total / audio : 0,
           audio ? total * 100 / audio % 100 : 0, (int)(t.slowest / 1000), t.peak, t.crc, text);
    vTaskDelay(pdMS_TO_TICKS(20)); /* let the idle task run */
}

static void test_task(void *arg)
{
    static const char *const phrases[] = {
        "I made you a strawberry sticker",
        "I was just resting my whiskers",
        "For me? What did you draw?",
        "Once there was a sleepy capybara who found a warm puddle, sat down in it with a friendly duck, "
        "and stayed there until the moon came up. Shall we go and look for another puddle tomorrow?",
    };
    tts_t *tts;

    memory("at start");
    tts_result_t r = tts_open(TTS_VOICE_PARTITION, "nothere", &tts);
    printf("TTSTEST missing partition: %s\n", tts_result_name(r));
    r = tts_open(TTS_VOICE_FILE, "/sdcard/voice.bin", &tts);
    printf("TTSTEST missing file: %s\n", tts_result_name(r));

    int64_t start = esp_timer_get_time();
    r = tts_open(TTS_VOICE_PARTITION, "voice", &tts);
    printf("TTSTEST open: %s, %d ms\n", tts_result_name(r), (int)((esp_timer_get_time() - start) / 1000));
    if (r == TTS_OK) {
        memory("open");
        for (size_t i = 0; i < sizeof(phrases) / sizeof(phrases[0]); i++) {
            speak(tts, phrases[i], 100, 100);
            speak(tts, phrases[i], 100, 90);
        }
        speak(tts, phrases[0], 150, 90);

        take_t t = {.stop_after = TTS_RATE / 2};
        r = tts_speak(tts, phrases[3], 100, 100, on_pcm, &t);
        printf("TTSTEST stop after 0.5 s: %s, %u samples\n", tts_result_name(r), (unsigned)t.samples);
        speak(tts, phrases[0], 100, 100); /* crc must match the first line */
        memory("after speech");
        tts_close(tts);
    }
    memory("closed");

    /* No PSRAM left: must fail politely */
    void *hog = heap_caps_malloc(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM), MALLOC_CAP_SPIRAM);
    r = tts_open(TTS_VOICE_PARTITION, "voice", &tts);
    printf("TTSTEST no memory: %s\n", tts_result_name(r));
    tts_close(tts);
    heap_caps_free(hog);

    int failed = 0;
    for (int i = 0; i < ROUNDS; i++) {
        take_t t = {0};
        if (tts_open(TTS_VOICE_PARTITION, "voice", &tts) != TTS_OK ||
            tts_speak(tts, phrases[2], 100, 90, on_pcm, &t) != TTS_OK) {
            failed++;
        }
        tts_close(tts);
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    printf("TTSTEST %d rounds of open, speak, close: %d failed\n", ROUNDS, failed);
    memory("at end");
    printf("TTSTEST stack used: %u of %u bytes\n", (unsigned)(STACK - uxTaskGetStackHighWaterMark(NULL)), STACK);
    printf("TTSTEST done\n");
    vTaskDelete(NULL);
}

void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(2000)); /* time to attach the console */
    xTaskCreatePinnedToCore(test_task, "tts_test", STACK, NULL, 5, NULL, 1);
}
