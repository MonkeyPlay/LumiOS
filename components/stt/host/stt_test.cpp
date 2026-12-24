// Host tests: memory limits, errors, leaks.   stt_test model.bin scratch_dir
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include <unistd.h>

#include <stt.h>

#include "stt_host_test.h"

using speech::port::g_fail_alloc;
using speech::port::g_live_objects;

static int g_failures{0};

#define CHECK(condition)                                                     \
    do                                                                       \
    {                                                                        \
        if (!(condition))                                                    \
        {                                                                    \
            printf("FAILED line %d: %s\n", __LINE__, #condition);            \
            g_failures++;                                                    \
        }                                                                    \
    } while (0)

static stt_config_t Config(const std::string &model, stt_model_source_t source)
{
    stt_config_t config = STT_CONFIG_DEFAULT();
    config.location = model.c_str();
    config.source = source;
    return config;
}

// Pushes count samples of noise in blocks of 20 ms, as an audio task would
static stt_err_t PushNoise(stt_handle_t h, size_t count, int amplitude = 3000)
{
    int16_t block[320];
    while (count > 0)
    {
        const size_t n{std::min<size_t>(count, 320)};
        for (size_t i = 0; i < n; i++)
            block[i] = rand() % (2 * amplitude + 1) - amplitude;
        stt_err_t err;
        while ((err = stt_push(h, block, n)) == STT_ERR_OVERRUN)
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        if (err != STT_OK)
            return err;
        count -= n;
    }
    return STT_OK;
}

static void TestEveryLength(const std::string &model)
{
    printf("chunks  rows  sram_peak  psram_peak  psram_pool\n");
    for (uint32_t chunks = 1; chunks <= 23; chunks++)
    {
        for (uint32_t sram : {32, 48, 64, 128, 256})
        {
            if (sram != 64 && chunks % 11 != 1)
                continue;
            stt_config_t config{Config(model, STT_MODEL_PARTITION)};
            config.max_audio_ms = chunks * 360;
            config.sram_bytes = sram * 1024;
            uint32_t sram_total, largest, psram_total;
            CHECK(stt_memory_needed(&config, &sram_total, &largest, &psram_total) == STT_OK);
            stt_handle_t h;
            CHECK(stt_open(&config, &h) == STT_OK);
            CHECK(PushNoise(h, chunks * 5760) == STT_OK);
            char text[STT_TEXT_MAX];
            stt_stats_t stats;
            CHECK(stt_transcribe(h, text, sizeof(text), &stats) == STT_OK);
            CHECK(stats.sram_total == sram_total && stats.psram_total == psram_total);
            CHECK(stats.sram_peak <= sram * 1024);
            CHECK(stats.psram_peak <= stats.psram_total);
            if (sram == 64)
                printf("%6u  %4u  %9u  %10u  %10u\n", chunks, (chunks * 9 + 3) / 4 * 4, stats.sram_peak, stats.psram_peak, stats.psram_total);
            // The next utterance starts from scratch
            CHECK(stt_push(h, reinterpret_cast<const int16_t *>(text), 100) == STT_OK);
            stt_reset(h);
            CHECK(PushNoise(h, 5000) == STT_OK);
            CHECK(stt_transcribe(h, text, sizeof(text), &stats) == STT_OK && stats.audio_ms == 312);
            stt_close(h);
            CHECK(g_live_objects == 0);
        }
    }
}

// Lengths that do not end on a chunk
static void TestOddLengths(const std::string &model, stt_model_source_t source)
{
    const stt_config_t config{Config(model, source)};
    stt_handle_t h;
    CHECK(stt_open(&config, &h) == STT_OK);
    char text[STT_TEXT_MAX];
    for (size_t samples : {0, 1, 1599, 1600, 2000, 5759, 5760, 5761, 6111, 6112, 6113, 6400, 11520, 11872, 11873, 17281, 23040, 23391, 23392, 40000, 131000, 132479, 132480})
    {
        stt_stats_t stats;
        CHECK(PushNoise(h, samples) == STT_OK);
        CHECK(stt_transcribe(h, text, sizeof(text), &stats) == STT_OK);
        CHECK(stats.audio_ms == samples / 16);
        if (samples < 1600)
            CHECK(text[0] == '\0');
    }
    CHECK(PushNoise(h, 132480 + 1) == STT_ERR_FULL);
    char small[4];
    CHECK(stt_transcribe(h, small, sizeof(small), nullptr) == STT_OK && strlen(small) < sizeof(small));

    std::vector<int16_t> block(24000);
    CHECK(stt_push(h, block.data(), block.size()) == STT_ERR_OVERRUN);

    CHECK(PushNoise(h, 60000) == STT_OK);
    std::thread canceller([&]
                          { std::this_thread::sleep_for(std::chrono::milliseconds(5)); stt_cancel(h); });
    const stt_err_t err{stt_transcribe(h, text, sizeof(text), nullptr)};
    canceller.join();
    CHECK(err == STT_ERR_CANCELLED || err == STT_OK);
    CHECK(PushNoise(h, 9000) == STT_OK);
    CHECK(stt_transcribe(h, text, sizeof(text), nullptr) == STT_OK);

    stt_handle_t second;
    CHECK(stt_open(&config, &second) == STT_ERR_BUSY && second == nullptr);
    stt_close(h);
    CHECK(g_live_objects == 0);
}

// Trying early must not change what is recognised at the end
static void TestTry(const std::string &model, stt_model_source_t source)
{
    std::vector<int16_t> audio(50000);
    std::ifstream clip("clips/4_story.wav", std::ios::binary);
    if (clip && clip.seekg(44))
        clip.read(reinterpret_cast<char *>(audio.data()), audio.size() * 2);
    else
        for (auto &v : audio)
            v = rand() % 6001 - 3000;
    const stt_config_t config{Config(model, source)};
    stt_handle_t h;
    CHECK(stt_open(&config, &h) == STT_OK);
    const auto push = [&](size_t from, size_t to)
    {
        for (; from < to; from += std::min<size_t>(320, to - from))
            while (stt_push(h, &audio[from], std::min<size_t>(320, to - from)) == STT_ERR_OVERRUN)
                std::this_thread::sleep_for(std::chrono::microseconds(100));
    };
    char whole[STT_TEXT_MAX], text[STT_TEXT_MAX];
    push(0, audio.size());
    CHECK(stt_transcribe(h, whole, sizeof(whole), nullptr) == STT_OK);
    printf("whole clip: \"%s\"\n", whole);
    volatile bool stop{false};
    for (size_t pause : {1000, 5760, 6200, 20000, 31111, 49999})
    {
        push(0, pause);
        CHECK(stt_try(h, text, sizeof(text), nullptr, &stop) == STT_OK);
        stop = true;
        CHECK(pause < 1600 || stt_try(h, text, sizeof(text), nullptr, &stop) == STT_ERR_CANCELLED);
        stop = false;
        push(pause, audio.size());
        CHECK(stt_try(h, text, sizeof(text), nullptr, &stop) == STT_OK && strcmp(text, whole) == 0);
        CHECK(stt_transcribe(h, text, sizeof(text), nullptr) == STT_OK && strcmp(text, whole) == 0);
    }
    stt_close(h);
    CHECK(g_live_objects == 0);
}

static void TestDecoderSetting(const std::string &model)
{
    stt_config_t config{Config(model, STT_MODEL_PARTITION)};
    stt_handle_t h;
    char text[STT_TEXT_MAX];
    for (stt_decoder_t decoder : {STT_DECODER_BEAM, STT_DECODER_GREEDY})
    {
        for (const char *words : {static_cast<const char *>(nullptr), "", "pip emma", "r2d2"})
        {
            config.decoder = decoder;
            std::string copy{words != nullptr ? words : ""};
            config.extra_words = words != nullptr ? copy.c_str() : nullptr;
            CHECK(stt_open(&config, &h) == STT_OK);
            copy.assign(copy.size(), 'x'); // the caller's text need not live on
            stt_stats_t stats;
            CHECK(PushNoise(h, 40000) == STT_OK);
            CHECK(stt_transcribe(h, text, sizeof(text), &stats) == STT_OK && stats.text_length == strlen(text));
            CHECK(stats.decode_ms <= stats.transcribe_ms);
            stt_close(h);
            CHECK(g_live_objects == 0);
        }
    }
}

static void TestAllocationFailures(const std::string &model, stt_model_source_t source)
{
    const stt_config_t config{Config(model, source)};
    int failures{0};
    for (int n = 0;; n++)
    {
        g_fail_alloc = n;
        stt_handle_t h;
        const stt_err_t err{stt_open(&config, &h)};
        const bool injected{g_fail_alloc < 0};
        g_fail_alloc = -1;
        if (!injected)
        {
            CHECK(err == STT_OK);
            stt_close(h);
            break;
        }
        failures++;
        CHECK(h == nullptr);
        CHECK(err == STT_ERR_NO_SRAM || err == STT_ERR_NO_PSRAM || err == STT_ERR_NO_TASK);
        CHECK(g_live_objects == 0);
    }
    printf("%d allocation failures handled\n", failures);
    CHECK(failures >= 6 && g_live_objects == 0);
}

static void Write(const std::string &path, const std::vector<char> &data, size_t size)
{
    std::ofstream(path, std::ios::binary).write(data.data(), size);
}

static void TestBadModels(const std::string &model, const std::string &directory)
{
    std::ifstream in(model, std::ios::binary);
    const std::vector<char> good{std::istreambuf_iterator<char>(in), {}};
    CHECK(good.size() == STT_MODEL_BYTES);
    const std::string path{directory + "/bad_model.bin"};
    char text[STT_TEXT_MAX];
    for (stt_model_source_t source : {STT_MODEL_PARTITION, STT_MODEL_FILE})
    {
        stt_handle_t h;
        const stt_config_t config{Config(path, source)};
        remove(path.c_str());
        CHECK(stt_open(&config, &h) == STT_ERR_NO_MODEL && h == nullptr && g_live_objects == 0);

        Write(path, good, 5'000'000);
        CHECK(stt_open(&config, &h) == STT_ERR_BAD_MODEL && h == nullptr && g_live_objects == 0);

        std::vector<char> bad(good.size(), static_cast<char>(0xff)); // erased flash
        Write(path, bad, bad.size());
        CHECK(stt_open(&config, &h) == STT_ERR_BAD_MODEL && h == nullptr && g_live_objects == 0);

        // Damaged from the middle on, including tensor headers
        bad = good;
        for (size_t i = 6'000'000; i < 13'400'000; i++)
            bad[i] = static_cast<char>(rand());
        Write(path, bad, bad.size());
        stt_err_t err{stt_open(&config, &h)};
        if (source == STT_MODEL_FILE)
        {
            CHECK(err == STT_OK);
            CHECK(PushNoise(h, 30000) == STT_OK);
            CHECK(stt_transcribe(h, text, sizeof(text), nullptr) == STT_ERR_BAD_MODEL && text[0] == '\0');
            stt_close(h);
        }
        else
        {
            CHECK(err == STT_ERR_BAD_MODEL && h == nullptr);
        }
        CHECK(g_live_objects == 0);
    }

    // Card removed after opening
    Write(path, good, good.size());
    const stt_config_t config{Config(path, STT_MODEL_FILE)};
    stt_handle_t h;
    CHECK(stt_open(&config, &h) == STT_OK);
    CHECK(PushNoise(h, 20000) == STT_OK);
    CHECK(truncate(path.c_str(), 3'000'000) == 0);
    CHECK(stt_transcribe(h, text, sizeof(text), nullptr) == STT_ERR_IO && text[0] == '\0');
    // And back again
    Write(path, good, good.size());
    CHECK(PushNoise(h, 20000) == STT_OK);
    CHECK(stt_transcribe(h, text, sizeof(text), nullptr) == STT_OK);
    stt_close(h);
    CHECK(g_live_objects == 0);
    remove(path.c_str());
}

int main(int argc, char **argv)
{
    if (argc != 3)
        return 2;
    const std::string model{argv[1]};
    TestAllocationFailures(model, STT_MODEL_PARTITION);
    TestAllocationFailures(model, STT_MODEL_FILE);
    TestBadModels(model, argv[2]);
    TestDecoderSetting(model);
    TestTry(model, STT_MODEL_PARTITION);
    TestTry(model, STT_MODEL_FILE);
    TestOddLengths(model, STT_MODEL_PARTITION);
    TestOddLengths(model, STT_MODEL_FILE);
    TestEveryLength(model);
    printf(g_failures == 0 ? "ALL PASSED\n" : "%d FAILED\n", g_failures);
    return g_failures != 0;
}
