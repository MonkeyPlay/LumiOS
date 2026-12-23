// Board test for components/stt. Results are the lines starting with STTTEST.
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "driver/sdmmc_host.h"
#include "esp_heap_caps.h"
#include "esp_partition.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "kernel_test.h"
#include "partition_file.h"
#include "sdmmc_cmd.h"
#include "stt.h"

#define SAY(format, ...) printf("STTTEST " format "\n", ##__VA_ARGS__)
#define SD_MOUNT  "/sdcard"
#define SD_MODEL  SD_MOUNT "/stt/model.bin"
#define MODEL_CRC 0x6a0939d4u // CRC-32 of model.bin

typedef struct {
    uint32_t offset, samples;
    char expected[120];
} clip_t;

typedef struct {
    char magic[8];
    uint32_t count;
    clip_t clips[];
} clips_t;

static const clips_t *s_clips;
static int s_failures;

static void check(bool ok, const char *what)
{
    if (!ok) {
        s_failures++;
    }
    SAY("%s %s", ok ? "PASS" : "FAIL", what);
}

static size_t sram_free(void)
{
    return heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

static size_t sram_largest(void)
{
    return heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

static size_t psram_free(void)
{
    return heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
}

static void show_heap(const char *when)
{
    SAY("heap %s: internal free=%u largest=%u min_ever=%u, psram free=%u largest=%u", when,
        (unsigned)sram_free(), (unsigned)sram_largest(),
        (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT), (unsigned)psram_free(),
        (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
}

// Same words, ignoring case and punctuation?
static bool same_text(const char *a, const char *b)
{
    for (;;) {
        while (*a && !strchr("abcdefghijklmnopqrstuvwxyz' ", *a | 0x20)) {
            a++;
        }
        if ((*a ? *a | 0x20 : 0) != (*b ? *b | 0x20 : 0)) {
            return false;
        }
        if (!*a) {
            return true;
        }
        a++;
        b++;
    }
}

// Pushes a clip like a microphone would: 20 ms every 20 ms
static stt_err_t push_clip(stt_handle_t h, const clip_t *clip)
{
    static int16_t block[320];
    const int16_t *pcm = (const int16_t *)((const char *)s_clips + clip->offset);
#if CONFIG_STT_TEST_REALTIME
    TickType_t wake = xTaskGetTickCount();
#endif
    for (uint32_t at = 0; at < clip->samples;) {
        uint32_t n = clip->samples - at < 320 ? clip->samples - at : 320;
        memcpy(block, pcm + at, n * sizeof(int16_t));
        stt_err_t err = stt_push(h, block, n);
#if CONFIG_STT_TEST_REALTIME
        if (err != STT_OK) {
            return err;
        }
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(20));
#else
        if (err == STT_ERR_OVERRUN) {
            vTaskDelay(1);
            continue;
        }
        if (err != STT_OK) {
            return err;
        }
#endif
        at += n;
    }
    return STT_OK;
}

static bool run_clip(stt_handle_t h, const clip_t *clip, const char *label, bool judge)
{
    char text[STT_TEXT_MAX];
    stt_stats_t t = { 0 };
    stt_err_t err = push_clip(h, clip);
    if (err == STT_OK) {
        err = stt_transcribe(h, text, sizeof(text), &t);
    } else {
        stt_reset(h);
    }
    if (err != STT_OK) {
        SAY("FAIL %s: %s", label, stt_err_name(err));
        s_failures++;
        return false;
    }
    SAY("%s audio=%" PRIu32 "ms transcribe=%" PRIu32 "ms preencode=%" PRIu32 "ms decode=%" PRIu32 "ms slowest_chunk=%" PRIu32
        "ms model_wait=%" PRIu32 "ms sram=%" PRIu32 "/%" PRIu32 " psram=%" PRIu32 "/%" PRIu32 " helper_stack_free=%" PRIu32
        " rms=%" PRIu32 " peak=%" PRIu32,
        label, t.audio_ms, t.transcribe_ms, t.preencode_ms, t.decode_ms, t.preencode_max_ms, t.model_wait_ms, t.sram_peak, t.sram_total,
        t.psram_peak, t.psram_total, t.helper_stack_free, t.audio_rms, t.audio_peak);
    SAY("  text: \"%s\"%s", text, !judge ? "" : same_text(clip->expected, text) ? " (exact)" : " (differs)");
    return true;
}

static stt_handle_t open_or_report(const stt_config_t *config, const char *label)
{
    stt_handle_t h;
    int64_t start = esp_timer_get_time();
    stt_err_t err = stt_open(config, &h);
    SAY("%s open: %s in %d ms", label, stt_err_name(err), (int)((esp_timer_get_time() - start) / 1000));
    return h;
}

static void run_all_clips(const stt_config_t *config, const char *label)
{
    stt_handle_t h = open_or_report(config, label);
    if (!h) {
        s_failures++;
        return;
    }
    show_heap("while open");
    for (uint32_t i = 0; i < s_clips->count; i++) {
        run_clip(h, &s_clips->clips[i], label, true);
    }
    stt_close(h);
}

// Speed against the size of the internal block, shortest and longest clip
static void sweep_sram(void)
{
    static const uint16_t sizes[] = { 32, 48, 64, 96, 128, 192, 256 };
    const clip_t *shortest = &s_clips->clips[0], *longest = shortest;
    for (uint32_t i = 1; i < s_clips->count; i++) {
        const clip_t *c = &s_clips->clips[i];
        shortest = c->samples < shortest->samples ? c : shortest;
        longest = c->samples > longest->samples ? c : longest;
    }
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        char label[32];
        stt_config_t config = STT_CONFIG_DEFAULT();
        config.sram_bytes = sizes[i] * 1024;
        snprintf(label, sizeof(label), "sweep %u KB", sizes[i]);
        stt_handle_t h = open_or_report(&config, label);
        if (h) {
            run_clip(h, shortest, label, false);
            run_clip(h, longest, label, false);
            stt_close(h);
        }
    }
}

static void test_errors(void)
{
    stt_handle_t h, second;
    size_t before = sram_free(), psram_before = psram_free();

    stt_config_t config = STT_CONFIG_DEFAULT();
    config.location = "nothere";
    check(stt_open(&config, &h) == STT_ERR_NO_MODEL && !h, "missing partition is reported");
    config.location = "clips";
    check(stt_open(&config, &h) == STT_ERR_BAD_MODEL && !h, "wrong partition is reported");
    config.source = STT_MODEL_FILE;
    config.location = "/nowhere/model.bin";
    check(stt_open(&config, &h) == STT_ERR_NO_MODEL && !h, "missing file is reported");

    config = (stt_config_t)STT_CONFIG_DEFAULT();
    config.sram_bytes = 480 * 1024;
    check(stt_open(&config, &h) == STT_ERR_NO_SRAM && !h, "too little internal RAM is reported");

    void *hog = heap_caps_malloc(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM), MALLOC_CAP_SPIRAM);
    config.sram_bytes = STT_SRAM_DEFAULT;
    check(stt_open(&config, &h) == STT_ERR_NO_PSRAM && !h, "too little PSRAM is reported");
    heap_caps_free(hog);

    check(stt_open(&config, &h) == STT_OK, "opens after the failures");
    check(stt_open(&config, &second) == STT_ERR_BUSY && !second, "second open is refused");
    char text[8];
    check(stt_transcribe(h, text, sizeof(text), NULL) == STT_OK && !text[0], "no audio gives no text");
    stt_close(h);

    SAY("after errors: internal %d, psram %d bytes not returned", (int)(before - sram_free()), (int)(psram_before - psram_free()));
    check(sram_free() == before && psram_free() == psram_before, "all memory returned");
}

static void test_repeats(void)
{
    stt_config_t config = STT_CONFIG_DEFAULT();
    size_t before = sram_free(), largest = sram_largest(), psram_before = psram_free();
    for (int i = 0; i < 5; i++) {
        stt_handle_t h;
        if (stt_open(&config, &h) != STT_OK) {
            check(false, "reopen");
            return;
        }
        push_clip(h, &s_clips->clips[0]);
        char text[STT_TEXT_MAX];
        stt_transcribe(h, text, sizeof(text), NULL);
        stt_close(h);
    }
    check(sram_free() == before && sram_largest() == largest && psram_free() == psram_before, "5 cycles leave memory unchanged");
}

static void test_card(void)
{
    sdmmc_card_t *card;
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.max_freq_khz = SDMMC_FREQ_HIGHSPEED;
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 1;
    slot.cmd = GPIO_NUM_1;
    slot.clk = GPIO_NUM_2;
    slot.d0 = GPIO_NUM_3;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    const esp_vfs_fat_sdmmc_mount_config_t mount = { .format_if_mount_failed = false, .max_files = 2 };
    esp_err_t err = esp_vfs_fat_sdmmc_mount(SD_MOUNT, &host, &slot, &mount, &card);
    if (err != ESP_OK) {
        SAY("card: not usable (%s), skipped", esp_err_to_name(err));
        return;
    }
    SAY("card: %s, %d kHz", card->cid.name, card->real_freq_khz);
    int fd = open(SD_MODEL, O_RDONLY);
    if (fd < 0) {
        SAY("card: no " SD_MODEL ", skipped");
    } else {
        void *buffer = heap_caps_malloc(8192, MALLOC_CAP_DMA);
        size_t total = 0;
        ssize_t n;
        int64_t start = esp_timer_get_time();
        while (buffer && total < 4 << 20 && (n = read(fd, buffer, 8192)) > 0) {
            total += n;
        }
        int64_t us = esp_timer_get_time() - start;
        SAY("card: read %u bytes in %d ms, %d KB/s", (unsigned)total, (int)(us / 1000), (int)(total * 1000LL / us));
        heap_caps_free(buffer);
        close(fd);
        stt_config_t config = STT_CONFIG_DEFAULT();
        config.source = STT_MODEL_FILE;
        config.location = SD_MODEL;
        run_all_clips(&config, "card");
    }
    esp_vfs_fat_sdcard_unmount(SD_MOUNT, card);
}

static const void *map(const char *label, uint32_t bytes, esp_partition_mmap_handle_t *handle)
{
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, label);
    const void *data = NULL;
    if (p) {
        esp_partition_mmap(p, 0, bytes ? bytes : p->size, ESP_PARTITION_MMAP_DATA, &data, handle);
    }
    return data;
}

void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(1500)); // let the USB console connect
    show_heap("at start");
    SAY("cache: instruction %d KB, data %d KB", CONFIG_ESP32S3_INSTRUCTION_CACHE_SIZE / 1024, CONFIG_ESP32S3_DATA_CACHE_SIZE / 1024);

    esp_partition_mmap_handle_t clips_map, model_map;
    s_clips = map("clips", 0, &clips_map);
    const uint8_t *model = map("model", STT_MODEL_BYTES, &model_map);
    if (!s_clips || memcmp(s_clips->magic, "STTCLIPS", 8) != 0 || !model) {
        SAY("FAIL clips or model partition is empty, see README.md");
        return;
    }
    check(esp_rom_crc32_le(0, model, STT_MODEL_BYTES) == MODEL_CRC, "model checksum");
    // The 32 MB of address space hold PSRAM and this once, not twice
    esp_partition_munmap(model_map);
    check(kernels_match_reference(), "SIMD kernels match plain C++");

    stt_config_t config = STT_CONFIG_DEFAULT();
    // First use of locks, files and the partition list allocates a little for good
    stt_close(open_or_report(&config, "warm-up"));

    test_errors();
    run_all_clips(&config, "flash");
    config.decoder = STT_DECODER_GREEDY;
    run_all_clips(&config, "greedy");
    config.decoder = STT_DECODER_BEAM;
    sweep_sram();
    test_repeats();

    if (partition_file_register("model") == ESP_OK) {
        config.source = STT_MODEL_FILE;
        config.location = "/part/model";
        run_all_clips(&config, "file");
    }
    test_card();

    show_heap("at end");
    SAY("main task stack: %u bytes never used of %d", (unsigned)uxTaskGetStackHighWaterMark(NULL), CONFIG_ESP_MAIN_TASK_STACK_SIZE);
    SAY("done, %d failures", s_failures);
}
