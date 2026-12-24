#include "selftest.h"

#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <unistd.h>
#include "audio.h"
#include "speech_gate.h"
#include "bsp/esp-bsp.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define TONE_HZ     1000
#define TONE_LEN    (AUDIO_RATE / 2)
#define SD_TEST_LEN (256 * 1024)
#define SD_TEST     BSP_SD_MOUNT_POINT "/lumitest.tmp"

static const char *TAG = "SELFTEST";

void memory_log(const char *when)
{
    ESP_LOGI("MEM", "%s: internal free=%u largest=%u min=%u | psram free=%u largest=%u min=%u", when,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM));
}

#if CONFIG_LUMIOS_SHOW_TRANSCRIPT
/* Amplitude of one frequency (Goertzel). */
static float tone_level(const int16_t *pcm, size_t n, float hz)
{
    float k = 2 * cosf(2 * (float)M_PI * hz / AUDIO_RATE), a = 0, b = 0;
    for (size_t i = 0; i < n; i++) {
        float c = pcm[i] + k * a - b;
        b = a;
        a = c;
    }
    return 2 * sqrtf(a * a + b * b - k * a * b) / n;
}

typedef struct {
    int16_t *pcm;
    SemaphoreHandle_t done;
} tone_job_t;

static void tone_task(void *arg)
{
    tone_job_t *job = arg;
    audio_play(job->pcm, TONE_LEN, NULL);
    xSemaphoreGive(job->done);
    vTaskDelete(NULL);
}

static void test_audio(void)
{
    int16_t *tone = heap_caps_malloc(TONE_LEN * 2, MALLOC_CAP_SPIRAM);
    int16_t *quiet = heap_caps_malloc(TONE_LEN * 2, MALLOC_CAP_SPIRAM);
    int16_t *heard = heap_caps_malloc(TONE_LEN * 2, MALLOC_CAP_SPIRAM);
    tone_job_t job = {.pcm = tone, .done = xSemaphoreCreateBinary()};
    volatile bool go = true;
    if (tone && quiet && heard && job.done) {
        for (int i = 0; i < TONE_LEN; i++) {
            tone[i] = 8000 * sinf(2 * (float)M_PI * TONE_HZ * i / AUDIO_RATE);
        }
        size_t nq = audio_record(quiet, TONE_LEN, &go);
        xTaskCreate(tone_task, "tone", 4096, &job, 6, NULL);
        int64_t t = esp_timer_get_time();
        size_t nh = audio_record(heard, TONE_LEN, &go);
        t = esp_timer_get_time() - t;
        xSemaphoreTake(job.done, portMAX_DELAY);

        int lo = INT16_MAX, hi = INT16_MIN;
        for (size_t i = 0; i < nq; i++) {
            lo = quiet[i] < lo ? quiet[i] : lo;
            hi = quiet[i] > hi ? quiet[i] : hi;
        }
        int low = INT_MAX, high = 0; /* background on the speech gate's scale */
        for (size_t i = 0; i + GATE_BLOCK <= nq; i += GATE_BLOCK) {
            int level = speech_gate_level(quiet + i);
            low = level < low ? level : low;
            high = level > high ? level : high;
        }
        float before = tone_level(quiet, nq, TONE_HZ), during = tone_level(heard, nh, TONE_HZ);
        ESP_LOGI(TAG, "mic: %s (room rms=%d range=%d..%d level=%d..%d)", hi > lo ? "PASS" : "FAIL no signal",
                 audio_rms(quiet, nq), lo, hi, low, high);
        ESP_LOGI(TAG, "speaker: %s (1 kHz level %.1f quiet, %.1f during tone; %u samples in %lld ms)",
                 during > 10 * before && during > 20 ? "HEARD" : "NOT HEARD", before, during,
                 (unsigned)nh, t / 1000);
    } else {
        ESP_LOGE(TAG, "audio: FAIL out of memory");
    }
    if (job.done) {
        vSemaphoreDelete(job.done);
    }
    free(tone);
    free(quiet);
    free(heard);
}

static void test_sd(void)
{
    ESP_LOGI(TAG, "sd: mounted, %llu MB",
             (uint64_t)bsp_sdcard->csd.capacity * bsp_sdcard->csd.sector_size / (1024 * 1024));

    uint8_t *buf = heap_caps_malloc(16384, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
    FILE *f = buf ? fopen(SD_TEST, "wbx") : NULL; /* x: never overwrite a file */
    if (!f) {
        ESP_LOGE(TAG, "sd: FAIL cannot create test file");
        free(buf);
        return;
    }
    setvbuf(f, NULL, _IONBF, 0);
    bool ok = true;
    int64_t t0 = esp_timer_get_time();
    for (int i = 0; i < SD_TEST_LEN / 16384; i++) {
        for (int j = 0; j < 16384; j++) {
            buf[j] = i * 31 + j;
        }
        ok &= fwrite(buf, 1, 16384, f) == 16384;
    }
    fclose(f);
    int64_t t1 = esp_timer_get_time();
    int fd = open(SD_TEST, O_RDONLY); /* fread without a buffer would go byte by byte */
    int64_t reading = 0;
    ok &= fd >= 0;
    for (int i = 0; ok && i < SD_TEST_LEN / 16384; i++) {
        int64_t t = esp_timer_get_time();
        ok &= read(fd, buf, 16384) == 16384;
        reading += esp_timer_get_time() - t;
        for (int j = 0; j < 16384; j++) {
            ok &= buf[j] == (uint8_t)(i * 31 + j);
        }
    }
    if (fd >= 0) {
        close(fd);
    }
    unlink(SD_TEST);
    free(buf);
    ESP_LOGI(TAG, "sd: %s write=%lld KB/s read=%lld KB/s", ok ? "PASS" : "FAIL data mismatch",
             SD_TEST_LEN / 1024 * 1000000LL / (t1 - t0), SD_TEST_LEN / 1024 * 1000000LL / (reading ? reading : 1));
}
#endif

void selftest_run(void)
{
    esp_err_t err = bsp_sdcard_mount();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "sd: NOT AVAILABLE (%s)", esp_err_to_name(err));
    }
#if CONFIG_LUMIOS_SHOW_TRANSCRIPT
    if (err == ESP_OK) {
        test_sd();
    }
    test_audio();
#endif
    memory_log("after selftest");
}
