/* Bring-up build: tap the face and Pip says something. Hold it to record,
 * release to hear the recording. */
#include <inttypes.h>
#include "audio.h"
#include "bsp/esp-bsp.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "pet.h"
#include "selftest.h"
#include "tts.h"

#define MAX_SECONDS 8
#define PEEK_MS     2500
#define VOLUME      70
#define TICK_MS     30
#define PIP_PITCH   100
#define PIP_SPEED   90

static const char *TAG = "lumios";
static const pet_t *s_pet = &pet_pip;

static const char *const s_lines[] = {
    "I was just resting my whiskers.",
    "For me? What did you draw?",
    "Then I'll wear it on my tummy.",
    "Did somebody say puddle?",
};

static SemaphoreHandle_t s_start;      /* given when a tap or hold begins */
static volatile bool s_holding;        /* finger is down after a long press */
static volatile bool s_held;           /* the interaction is a hold, not a tap */
static volatile bool s_busy;           /* recording or playing */
static volatile uint32_t s_worst_gap;  /* longest pause between UI ticks, ms */
static lv_timer_t *s_sleep_timer;

static void show(pet_state_t state)
{
    bsp_display_lock(-1);
    s_pet->set_state(state);
    bsp_display_unlock();
}

static void show_mouth(int percent)
{
    bsp_display_lock(-1);
    s_pet->set_mouth(percent);
    bsp_display_unlock();
}

static void fall_asleep(lv_timer_t *t)
{
    lv_timer_pause(t);
    if (!s_busy) {
        s_pet->set_state(PET_ASLEEP);
    }
}

static void ui_tick(lv_timer_t *t)
{
    static uint32_t last;
    uint32_t now = esp_timer_get_time() / 1000;
    if (last && now - last > s_worst_gap) {
        s_worst_gap = now - last;
    }
    last = now;
}

static void on_touch(lv_event_t *e)
{
    switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED:
        if (!s_busy) {
            s_pet->set_state(PET_PEEKING);
            lv_timer_reset(s_sleep_timer);
            lv_timer_resume(s_sleep_timer);
        }
        break;
    case LV_EVENT_SHORT_CLICKED:
        if (!s_busy) {
            s_busy = true;
            s_held = false;
            xSemaphoreGive(s_start);
        }
        break;
    case LV_EVENT_LONG_PRESSED:
        if (!s_busy) {
            s_busy = true;
            s_holding = true;
            s_held = true;
            xSemaphoreGive(s_start);
        }
        break;
    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:
        s_holding = false;
        break;
    default:
        break;
    }
}

static bool on_speech(const int16_t *pcm, size_t count, void *ctx)
{
    int64_t *first = ctx;
    if (*first == 0) {
        *first = esp_timer_get_time();
        show(PET_SPEAKING);
    }
    show_mouth(audio_level(pcm, count));
    audio_play(pcm, count, NULL); /* blocks, which paces the speech */
    return true;
}

static void say(const char *text)
{
    int64_t start = esp_timer_get_time(), first = 0;
    tts_t *tts;
    tts_result_t result = tts_open(TTS_VOICE_PARTITION, "voice", &tts);
    if (result == TTS_OK) {
        result = tts_speak(tts, text, PIP_PITCH, PIP_SPEED, on_speech, &first);
        tts_close(tts);
    }
    show_mouth(0);
    ESP_LOGI(TAG, "spoke: %s, first audio after %lld ms, worst UI gap %" PRIu32 " ms", tts_result_name(result),
             first ? (first - start) / 1000 : -1, s_worst_gap);
    s_worst_gap = 0;
}

static void echo(int16_t *pcm)
{
    show(PET_LISTENING);
    int64_t t = esp_timer_get_time();
    size_t n = audio_record(pcm, MAX_SECONDS * AUDIO_RATE, &s_holding);
    t = esp_timer_get_time() - t;
    unsigned clipped = 0;
    for (size_t i = 0; i < n; i++) {
        clipped += pcm[i] == INT16_MAX || pcm[i] == INT16_MIN;
    }
    ESP_LOGI(TAG, "recorded %u ms in %lld ms, rms=%d, clipped=%u, worst UI gap %" PRIu32 " ms",
             (unsigned)(n * 1000 / AUDIO_RATE), t / 1000, audio_rms(pcm, n), clipped, s_worst_gap);
    s_worst_gap = 0;
    show(PET_SPEAKING);
    audio_play(pcm, n, show_mouth);
    ESP_LOGI(TAG, "played back, worst UI gap %" PRIu32 " ms", s_worst_gap);
    s_worst_gap = 0;
}

void app_main(void)
{
    s_start = xSemaphoreCreateBinary();
    int16_t *pcm = heap_caps_malloc(MAX_SECONDS * AUDIO_RATE * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    if (!s_start || !pcm || bsp_display_start() == NULL) {
        ESP_LOGE(TAG, "Startup failed");
        return;
    }

    /* LVGL is not thread safe: hold the lock for every call outside its callbacks. */
    ESP_ERROR_CHECK(bsp_display_lock(-1));
    lv_obj_t *screen = lv_screen_active();
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    s_pet->create(screen);
    s_sleep_timer = lv_timer_create(fall_asleep, PEEK_MS, NULL);
    lv_timer_pause(s_sleep_timer);
    lv_timer_create(ui_tick, TICK_MS, NULL);
    bsp_display_unlock();
    memory_log("display ready");

    ESP_ERROR_CHECK(audio_init());
    audio_set_volume(VOLUME);
    selftest_run();

    bsp_display_lock(-1);
    lv_obj_add_event_cb(screen, on_touch, LV_EVENT_ALL, NULL);
    bsp_display_unlock();
    s_worst_gap = 0;
    ESP_LOGI(TAG, "%s is ready: tap to hear a line, hold to record", s_pet->name);
    unsigned line = 0;

    while (true) {
        if (xSemaphoreTake(s_start, pdMS_TO_TICKS(10000)) != pdTRUE) {
            ESP_LOGI(TAG, "idle, worst UI gap %" PRIu32 " ms", s_worst_gap);
            s_worst_gap = 0;
            continue;
        }
        if (s_held) {
            echo(pcm);
        } else {
            say(s_lines[line++ % (sizeof(s_lines) / sizeof(s_lines[0]))]);
        }
        memory_log("after interaction");
        show(PET_ASLEEP);
        s_busy = false;
    }
}
