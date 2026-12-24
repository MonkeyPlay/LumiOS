// The C interface: audio buffering, the helper task and memory. The model itself is in
// ../engine.
#include <stt.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <new>

#include <conformer.h>
#include <conformer_pre_encode.h>
#include <conformer_preprocessing.h>
#include <conformer_tokenizer.h>
#include <stt_engine_config.h>
#include <tlib_ops.h>
#include <tlib_parallel.h>

#include "stt_decoder.h"
#include "stt_lm_data.h"
#include "stt_model.h"
#include "stt_port.h"

namespace speech
{

    namespace
    {

        constexpr uint32_t kMaxChunks{STT_MAX_AUDIO_MS / 360};
        static_assert(kMaxChunks * 360 == STT_MAX_AUDIO_MS);
        constexpr uint32_t kWindow{kChunkSize + kChunkOverlap}; // samples to encode one chunk
        constexpr uint32_t kRingSamples{4 * kChunkSize + kChunkOverlap};
        constexpr uint32_t kSamplesPerRow{kChunkSize / kChunkRows};
        // Shorter audio cannot hold a word
        constexpr uint32_t kMinSamples{STT_SAMPLE_RATE / 10};
        constexpr uint32_t kMinRows{8};
        constexpr size_t kHelperStack{4096};
        constexpr int64_t kYieldUs{100'000};

        uint32_t MaxRows(const uint32_t chunks) { return (chunks * kChunkRows + 3) / 4 * 4; }

        // Work area in PSRAM for a forward pass over n rows, and at least what PreEncode
        // needs. Fitted to the measured use; host/stt_test.cpp runs every length with it.
        size_t PsramPool(const uint32_t chunks)
        {
            const size_t rows{MaxRows(chunks)};
            const size_t forward{std::max(16 * rows * rows + 8500 * rows, 10400 * rows)};
            const size_t pre_encode{304 * 1024};
            return (std::max(forward, pre_encode) + 8 * 1024) / 64 * 64;
        }

    } // namespace

    // Everything two tasks touch at the same time. Static, because atomic operations do
    // not work in PSRAM.
    static struct
    {
        std::atomic<bool> open{false};
        std::atomic<bool> exit{false};
        std::atomic<bool> flush{false};
        std::atomic<bool> job{false};
        std::atomic<bool> cancel{false};
        std::atomic<uint32_t> written{0};  // samples pushed
        std::atomic<uint32_t> consumed{0}; // samples no longer needed

        // Current ParallelFor()
        bool parallel{false}; // only changed while the helper is idle
        tlib::ops::RangeFn function;
        const void *context;
        uint32_t n, grain;
        std::atomic<uint32_t> next{0};

        port::Semaphore *work{nullptr}, *idle{nullptr}, *job_done{nullptr};
    } s;

    static void RunJob(const unsigned worker)
    {
        while (true)
        {
            const uint32_t begin{s.next.fetch_add(s.grain, std::memory_order_relaxed)};
            if (begin >= s.n)
            {
                return;
            }
            s.function(s.context, begin, std::min(begin + s.grain, s.n), worker);
        }
    }

    static void Encode(stt_recogniser *h, const int16_t *audio, uint32_t rows);
    static void Helper(void *argument);

} // namespace speech

void tlib::ops::ParallelFor(const uint32_t n, const uint32_t grain, const RangeFn fn, const void *context)
{
    using speech::s;
    if (!s.parallel || n <= grain)
    {
        fn(context, 0, n, 0);
        return;
    }
    s.function = fn;
    s.context = context;
    s.n = n;
    s.grain = grain;
    s.next.store(0, std::memory_order_relaxed);
    s.job.store(true, std::memory_order_release);
    speech::port::Give(s.work);
    speech::RunJob(0);
    speech::port::Take(s.job_done);
}

struct stt_recogniser
{
    explicit stt_recogniser(const float gain) : preprocessor(gain) {}

    conformer::Preprocessor preprocessor;
    stt_config_t config;
    uint32_t max_samples;
    size_t psram_pool_bytes;
    uint8_t *sram_pool, *psram_pool;
    int16_t *ring;     // [kRingSamples]
    int16_t *window;   // [kWindow]
    float *embeddings; // [MaxRows, kEmbeddingDimension]
    speech::port::Task *helper;

    // Written by the helper while recording, by stt_transcribe() after it is idle
    uint32_t rows;
    int64_t encode_us, encode_max_us;

    // Level of the pushed audio
    uint64_t square_sum;
    uint32_t peak;
    int64_t last_yield_us;
    const volatile bool *stop; // of stt_try(), or null

    speech::ExtraWords extra_words;
};

namespace speech
{

    // Runs the part of the model that needs no context over one window of audio and
    // appends the first rows of the result.
    static void Encode(stt_recogniser *h, const int16_t *audio, const uint32_t rows)
    {
        g_model.Acquire(kGroupPreEncode);
        const int64_t start{port::NowUs()};
        {
            const tlib::TensorView<int16_t> x({kWindow}, {1}, audio, 0, false);
            const auto y = conformer::PreEncode(h->preprocessor.Forward(x, kWindow));
            assert(y.Shape(0) == kChunkRows && y.Shape(1) == conformer::kEmbeddingDimension);
            std::memcpy(h->embeddings + h->rows * conformer::kEmbeddingDimension, y.DataImm(),
                        rows * conformer::kEmbeddingDimension * sizeof(float));
        }
        h->rows += rows;
        const int64_t elapsed{port::NowUs() - start};
        h->encode_us += elapsed;
        h->encode_max_us = std::max(h->encode_max_us, elapsed);
    }

    static void CopyFromRing(const stt_recogniser *h, const uint32_t position, const uint32_t count)
    {
        const uint32_t begin{position % kRingSamples};
        const uint32_t first{std::min(count, kRingSamples - begin)};
        std::memcpy(h->window, h->ring + begin, first * sizeof(int16_t));
        std::memcpy(h->window + first, h->ring, (count - first) * sizeof(int16_t));
    }

    static void EncodeFullChunks(stt_recogniser *h)
    {
        while (true)
        {
            const uint32_t position{s.consumed.load(std::memory_order_relaxed)};
            if (s.written.load(std::memory_order_acquire) - position < kWindow)
            {
                return;
            }
            CopyFromRing(h, position, kWindow);
            s.consumed.store(position + kChunkSize, std::memory_order_release);
            Encode(h, h->window, kChunkRows);
        }
    }

    static void Helper(void *argument)
    {
        auto *h = static_cast<stt_recogniser *>(argument);
        while (true)
        {
            port::Take(s.work);
            if (s.exit)
            {
                return;
            }
            if (s.job.exchange(false, std::memory_order_acquire))
            {
                RunJob(1);
                port::Give(s.job_done);
                continue;
            }
            const bool flush{s.flush.exchange(false)};
            if (s.written.load(std::memory_order_acquire) > 0)
            {
                // First audio of an utterance: get the first weights ready, then the next
                g_model.Acquire(kGroupPreEncode);
                g_model.Prefetch(kGroupLayer0);
                EncodeFullChunks(h);
            }
            if (flush)
            {
                port::Give(s.idle);
            }
        }
    }

    // Waits until the helper has worked through all full chunks
    static void Drain(void)
    {
        s.flush = true;
        port::Give(s.work);
        port::Take(s.idle);
    }

    // Encodes what is left after the last full chunk and rounds the number of rows up to
    // the multiple of 4 that the kernels need
    static void EncodeTail(stt_recogniser *h)
    {
        uint32_t position{s.consumed}, left{s.written - s.consumed};
        while (left > kChunkOverlap || (left > 0 && h->rows == 0))
        {
            const uint32_t count{std::min(left, kWindow)};
            CopyFromRing(h, position, count);
            std::memset(h->window + count, 0, (kWindow - count) * sizeof(int16_t));
            uint32_t rows{std::min((left + kSamplesPerRow - 1) / kSamplesPerRow, kChunkRows)};
            while (rows < kChunkRows && ((h->rows + rows) % 4 != 0 || h->rows + rows < kMinRows))
            {
                rows++;
            }
            Encode(h, h->window, rows);
            position += std::min(left, kChunkSize);
            left -= std::min(left, kChunkSize);
        }
        while (h->rows % 4 != 0)
        {
            float *const end{h->embeddings + h->rows * conformer::kEmbeddingDimension};
            std::memcpy(end, end - conformer::kEmbeddingDimension, conformer::kEmbeddingDimension * sizeof(float));
            h->rows++;
        }
    }

    // Before each layer
    static bool OnLayer(void *context, const uint32_t layer)
    {
        auto *h = static_cast<stt_recogniser *>(context);
        g_model.Acquire(kGroupLayer0 + layer);
        if (layer < conformer::kLayers)
        {
            g_model.Prefetch(kGroupLayer0 + layer + 1);
        }
        if (port::NowUs() - h->last_yield_us > kYieldUs)
        {
            port::Yield();
            h->last_yield_us = port::NowUs();
        }
        return !s.cancel && !(h->stop != nullptr && *h->stop) && g_model.Error() == STT_OK;
    }

    // Forgets the utterance, including the recording itself. Helper must be idle.
    static void Clear(stt_recogniser *h)
    {
        std::memset(h->ring, 0, kRingSamples * sizeof(int16_t));
        std::memset(h->window, 0, kWindow * sizeof(int16_t));
        s.written = 0;
        s.consumed = 0;
        g_model.ClearError();
        h->rows = 0;
        h->encode_us = h->encode_max_us = 0;
        h->square_sum = 0;
        h->peak = 0;
    }

    static stt_err_t CheckConfig(const stt_config_t *config)
    {
        const bool valid{config != nullptr && config->location != nullptr &&
                         (config->source == STT_MODEL_PARTITION || config->source == STT_MODEL_FILE) &&
                         config->max_audio_ms >= 360 && config->max_audio_ms <= STT_MAX_AUDIO_MS &&
                         config->sram_bytes >= STT_SRAM_MIN && config->input_gain > 0.0f &&
                         (config->decoder == STT_DECODER_BEAM || config->decoder == STT_DECODER_GREEDY) &&
                         config->helper_core >= -1 && config->helper_core <= 1 && config->helper_priority >= 1};
        return valid ? STT_OK : STT_ERR_ARG;
    }

    static uint32_t Chunks(const stt_config_t &config) { return (config.max_audio_ms + 359) / 360; }

    static uint32_t SramTotal(const stt_config_t &config)
    {
        return config.sram_bytes / 64 * 64 + kHelperStack + (config.source == STT_MODEL_FILE ? ModelStore::FileSram() : 0);
    }

    static uint32_t PsramTotal(const stt_config_t &config)
    {
        return PsramPool(Chunks(config)) + sizeof(stt_recogniser) + (kRingSamples + kWindow) * sizeof(int16_t) +
               MaxRows(Chunks(config)) * conformer::kEmbeddingDimension * sizeof(float) +
               (config.source == STT_MODEL_FILE ? ModelStore::FilePsram() : 0);
    }

    // Turns the scores into text, then wipes them. Returns the length of the complete text.
    static size_t DecodeText(const stt_recogniser *h, const tlib::Tensor<float> &logits, char *text, const size_t text_size)
    {
        int32_t length{-1};
        LanguageModel lm;
        if (h->config.decoder == STT_DECODER_BEAM && lm.Open(kLanguageModelData, LanguageModelSize()))
        {
            length = BeamDecode(logits.DataImm(), logits.Shape(0), lm, h->extra_words, DecoderWeights{}, text, text_size);
        }
        if (length < 0)
        {
            const auto tokens = tlib::ops::argmax(logits);
            length = conformer::Decode(tokens, text, text_size);
            std::memset(tokens.Data(), 0, tokens.Bytes());
        }
        std::memset(logits.Data(), 0, logits.Bytes());
        return length;
    }

    // The next part of the caller's PSRAM block, or memory of its own if there is none
    static void *TakePsram(const stt_config_t &config, size_t *used, const size_t size)
    {
        if (config.psram_block == nullptr)
        {
            return port::Alloc(port::Memory::Psram, size);
        }
        void *const part{static_cast<uint8_t *>(config.psram_block) + *used};
        *used += (size + 63) / 64 * 64;
        return *used <= config.psram_bytes ? part : nullptr;
    }

    static stt_err_t OpenAll(stt_recogniser *h)
    {
        const stt_config_t &config{h->config};
        const uint32_t chunks{Chunks(config)};

        // The internal block first: it is the most likely to fail
        const size_t sram_bytes{config.sram_bytes / 64 * 64};
        h->sram_pool = static_cast<uint8_t *>(config.sram_block != nullptr ? config.sram_block : port::Alloc(port::Memory::Sram, sram_bytes));
        if (h->sram_pool == nullptr)
        {
            return STT_ERR_NO_SRAM;
        }
        h->psram_pool_bytes = PsramPool(chunks);
        size_t used{0};
        h->psram_pool = static_cast<uint8_t *>(TakePsram(config, &used, h->psram_pool_bytes));
        h->ring = static_cast<int16_t *>(TakePsram(config, &used, kRingSamples * sizeof(int16_t)));
        h->window = static_cast<int16_t *>(TakePsram(config, &used, kWindow * sizeof(int16_t)));
        h->embeddings = static_cast<float *>(TakePsram(
            config, &used, MaxRows(chunks) * conformer::kEmbeddingDimension * sizeof(float)));
        if (h->psram_pool == nullptr || h->ring == nullptr || h->window == nullptr || h->embeddings == nullptr)
        {
            return STT_ERR_NO_PSRAM;
        }
        tlib::heap::Initialize(h->sram_pool, sram_bytes, h->psram_pool, h->psram_pool_bytes);

        const stt_err_t err{g_model.Open(config)};
        if (err != STT_OK)
        {
            return err;
        }

        s.work = port::CreateSemaphore();
        s.idle = port::CreateSemaphore();
        s.job_done = port::CreateSemaphore();
        if (s.work == nullptr || s.idle == nullptr || s.job_done == nullptr)
        {
            return STT_ERR_NO_SRAM;
        }
        s.exit = s.flush = s.job = s.cancel = false;
        s.parallel = false;
        Clear(h);
        g_model.Prefetch(kGroupPreEncode);
        h->helper = port::StartTask(Helper, h, "stt_help", kHelperStack, config.helper_priority, config.helper_core);
        return h->helper != nullptr ? STT_OK : STT_ERR_NO_TASK;
    }

    static void CloseAll(stt_recogniser *h)
    {
        if (h->helper != nullptr)
        {
            s.exit = true;
            port::Give(s.work);
            port::JoinTask(h->helper);
            Clear(h);
        }
        port::DeleteSemaphore(s.work);
        port::DeleteSemaphore(s.idle);
        port::DeleteSemaphore(s.job_done);
        s.work = s.idle = s.job_done = nullptr;
        g_model.Close();
        tlib::heap::Deinitialize();
        if (h->config.psram_block == nullptr)
        {
            port::Free(h->embeddings);
            port::Free(h->window);
            port::Free(h->ring);
            port::Free(h->psram_pool);
        }
        if (h->sram_pool != h->config.sram_block)
        {
            port::Free(h->sram_pool);
        }
        h->~stt_recogniser();
        port::Free(h);
        s.open = false;
    }

} // namespace speech

using namespace speech;

extern "C" stt_err_t stt_open(const stt_config_t *config, stt_handle_t *out)
{
    if (out == nullptr)
    {
        return STT_ERR_ARG;
    }
    *out = nullptr;
    stt_err_t err{CheckConfig(config)};
    if (err != STT_OK)
    {
        return err;
    }
    if (s.open.exchange(true))
    {
        return STT_ERR_BUSY;
    }
    void *memory = port::Alloc(port::Memory::Psram, sizeof(stt_recogniser));
    if (memory == nullptr)
    {
        s.open = false;
        return STT_ERR_NO_PSRAM;
    }
    std::memset(memory, 0, sizeof(stt_recogniser));
    auto *h = new (memory) stt_recogniser(config->input_gain);
    h->config = *config;
    h->max_samples = config->max_audio_ms * (STT_SAMPLE_RATE / 1000);
    h->extra_words.Add(config->extra_words);
    h->config.extra_words = nullptr; // not kept: it may not live as long as h
    err = OpenAll(h);
    if (err != STT_OK)
    {
        CloseAll(h);
        return err;
    }
    *out = h;
    return STT_OK;
}

extern "C" stt_err_t stt_push(stt_handle_t h, const int16_t *samples, const size_t count)
{
    if (h == nullptr || (samples == nullptr && count > 0))
    {
        return STT_ERR_ARG;
    }
    const uint32_t written{s.written.load(std::memory_order_relaxed)};
    if (count > h->max_samples - written)
    {
        return STT_ERR_FULL;
    }
    if (count > kRingSamples - (written - s.consumed.load(std::memory_order_acquire)))
    {
        return STT_ERR_OVERRUN;
    }
    for (size_t i = 0; i < count; i++)
    {
        const int32_t v{samples[i]};
        h->ring[(written + i) % kRingSamples] = samples[i];
        h->square_sum += static_cast<uint32_t>(v * v);
        h->peak = std::max<uint32_t>(h->peak, v < 0 ? -v : v);
    }
    const uint32_t total{written + static_cast<uint32_t>(count)};
    s.written.store(total, std::memory_order_release);
    if (written == 0 || total - s.consumed.load(std::memory_order_relaxed) >= kWindow)
    {
        port::Give(s.work);
    }
    return STT_OK;
}

static stt_err_t Transcribe(stt_handle_t h, char *text, const size_t text_size, stt_stats_t *stats)
{
    if (h == nullptr || text == nullptr || text_size == 0)
    {
        return STT_ERR_ARG;
    }
    text[0] = '\0';
    s.cancel = false;
    const int64_t start{port::NowUs()};
    h->last_yield_us = start;
    const int64_t waited{g_model.wait_us};
    size_t text_length{0};
    int64_t decode_us{0};
    stt_err_t err{STT_OK};

    Drain();
    const uint32_t samples{s.written};
    if (samples >= kMinSamples)
    {
        s.parallel = true;
        EncodeTail(h);
        const tlib::TensorView<float> x({h->rows, conformer::kEmbeddingDimension}, {conformer::kEmbeddingDimension, 1},
                                        h->embeddings, 0, false);
        const auto logits = conformer::Forward(x, OnLayer, h);
        s.parallel = false;
        err = g_model.Error();
        if (err == STT_OK && logits.Dim() == 0)
        {
            err = STT_ERR_CANCELLED;
        }
        if (err == STT_OK)
        {
            const int64_t decode_start{port::NowUs()};
            text_length = DecodeText(h, logits, text, text_size);
            decode_us = port::NowUs() - decode_start;
        }
    }

    if (stats != nullptr)
    {
        *stats = stt_stats_t{};
        stats->audio_ms = samples / (STT_SAMPLE_RATE / 1000);
        stats->transcribe_ms = (port::NowUs() - start) / 1000;
        stats->preencode_ms = h->encode_us / 1000;
        stats->preencode_max_ms = h->encode_max_us / 1000;
        stats->model_wait_ms = (g_model.wait_us - waited) / 1000;
        stats->sram_peak = tlib::heap::MaxUsage(tlib::heap::Type::SRAM);
        stats->sram_total = SramTotal(h->config);
        stats->psram_peak = tlib::heap::MaxUsage(tlib::heap::Type::PSRAM);
        stats->psram_total = PsramTotal(h->config);
        stats->helper_stack_free = std::min(port::TaskStackFree(h->helper), g_model.ReaderStackFree());
        stats->audio_rms = samples > 0 ? std::sqrt(static_cast<float>(h->square_sum / samples)) : 0;
        stats->audio_peak = h->peak;
        stats->text_length = text_length;
        stats->decode_ms = decode_us / 1000;
    }
    return err;
}

extern "C" stt_err_t stt_transcribe(stt_handle_t h, char *text, const size_t text_size, stt_stats_t *stats)
{
    const stt_err_t err{Transcribe(h, text, text_size, stats)};
    if (err != STT_ERR_ARG)
    {
        Clear(h);
    }
    return err;
}

extern "C" stt_err_t stt_try(stt_handle_t h, char *text, const size_t text_size, stt_stats_t *stats, const volatile bool *stop)
{
    if (h == nullptr || stop == nullptr)
    {
        return STT_ERR_ARG;
    }
    h->stop = stop;
    const stt_err_t err{Transcribe(h, text, text_size, stats)};
    h->stop = nullptr;
    // Only whole chunks stay encoded: the rest was padded and is still in the ring
    h->rows = s.consumed / kChunkSize * kChunkRows;
    g_model.ClearError();
    return err;
}

extern "C" void stt_reset(stt_handle_t h)
{
    if (h != nullptr)
    {
        Drain();
        Clear(h);
    }
}

extern "C" void stt_cancel(stt_handle_t h)
{
    if (h != nullptr)
    {
        s.cancel = true;
    }
}

extern "C" void stt_close(stt_handle_t h)
{
    if (h != nullptr)
    {
        CloseAll(h);
    }
}

extern "C" stt_err_t stt_memory_needed(const stt_config_t *config, uint32_t *sram_bytes, uint32_t *largest_sram, uint32_t *psram_bytes)
{
    const stt_err_t err{CheckConfig(config)};
    if (err != STT_OK || sram_bytes == nullptr || largest_sram == nullptr || psram_bytes == nullptr)
    {
        return STT_ERR_ARG;
    }
    *sram_bytes = SramTotal(*config);
    *largest_sram = config->sram_bytes;
    *psram_bytes = PsramTotal(*config);
    return STT_OK;
}

extern "C" const char *stt_err_name(const stt_err_t err)
{
    static const char *const names[]{"ok", "invalid argument", "already open", "model not found", "wrong or damaged model",
                                     "not enough internal RAM", "not enough PSRAM", "helper task not started",
                                     "audio overrun", "utterance too long", "model read error", "cancelled"};
    return static_cast<size_t>(err) < sizeof(names) / sizeof(names[0]) ? names[err] : "unknown";
}
