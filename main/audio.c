#include "audio.h"

#include <math.h>
#include <string.h>
#include "bsp/esp-bsp.h"
#include "esp_check.h"

#define MIC_GAIN_DB 37.5f /* the codec's maximum */
/* Distant speech is only about rms 150 at full codec gain, but close speech clips at 8. */
#define MIC_DIGITAL_GAIN 4
/* Receive buffers fill with old sound while nobody reads; drop that much first. */
#define STALE_SAMPLES 1600

static const char *TAG = "audio";
static esp_codec_dev_handle_t s_speaker, s_mic;

/* The codecs run in stereo: mono mode played and captured nothing usable on this
 * board. Callers see mono: both microphones averaged, both outputs the same. */
#define CHANNELS 2

esp_err_t audio_init(void)
{
    s_speaker = bsp_audio_codec_speaker_init();
    s_mic = bsp_audio_codec_microphone_init();
    ESP_RETURN_ON_FALSE(s_speaker && s_mic, ESP_FAIL, TAG, "codec init failed");

    esp_codec_dev_sample_info_t fmt = {
        .sample_rate = AUDIO_RATE,
        .channel = CHANNELS,
        .bits_per_sample = 16,
    };
    ESP_RETURN_ON_FALSE(esp_codec_dev_open(s_speaker, &fmt) == ESP_CODEC_DEV_OK, ESP_FAIL, TAG, "speaker open failed");
    ESP_RETURN_ON_FALSE(esp_codec_dev_open(s_mic, &fmt) == ESP_CODEC_DEV_OK, ESP_FAIL, TAG, "mic open failed");
    esp_codec_dev_set_in_gain(s_mic, MIC_GAIN_DB);
    /* The first playback takes a buffer that is kept. Taken later, it would split the
     * internal memory, and the recogniser could not open. */
    static const int16_t silence[AUDIO_BLOCK];
    audio_play(silence, AUDIO_BLOCK, NULL);
    return ESP_OK;
}

void audio_shut_down(void)
{
    esp_codec_dev_close(s_mic);
    esp_codec_dev_close(s_speaker);
}

void audio_set_volume(int percent)
{
    esp_codec_dev_set_out_vol(s_speaker, percent);
}

int audio_rms(const int16_t *pcm, size_t count)
{
    int64_t sum = 0;
    for (size_t i = 0; i < count; i++) {
        sum += (int32_t)pcm[i] * pcm[i];
    }
    return count ? (int)sqrtf((float)sum / count) : 0;
}

int audio_level(const int16_t *pcm, size_t count)
{
    int level = audio_rms(pcm, count) / 60;
    return level > 100 ? 100 : level;
}

size_t audio_listen(size_t max, volatile bool *keep_going, int tail,
                    bool (*on_block)(const int16_t *pcm, void *ctx), void *ctx)
{
    static int16_t raw[AUDIO_BLOCK * CHANNELS], mono[AUDIO_BLOCK];
    for (int i = 0; i < STALE_SAMPLES / AUDIO_BLOCK; i++) {
        esp_codec_dev_read(s_mic, raw, sizeof(raw));
    }
    size_t n = 0;
    while ((*keep_going || tail-- > 0) && n + AUDIO_BLOCK <= max) {
        if (esp_codec_dev_read(s_mic, raw, sizeof(raw)) != ESP_CODEC_DEV_OK) {
            ESP_LOGE(TAG, "mic read failed");
            break;
        }
        for (int i = 0; i < AUDIO_BLOCK; i++) {
            int32_t v = (raw[2 * i] + raw[2 * i + 1]) * MIC_DIGITAL_GAIN / 2;
            mono[i] = v > INT16_MAX ? INT16_MAX : v < INT16_MIN ? INT16_MIN : v;
        }
        n += AUDIO_BLOCK;
        if (!on_block(mono, ctx)) {
            break;
        }
    }
    /* Do not leave the last words in memory. */
    memset(raw, 0, sizeof(raw));
    memset(mono, 0, sizeof(mono));
    return n;
}

static bool store_block(const int16_t *pcm, void *ctx)
{
    int16_t **next = ctx;
    memcpy(*next, pcm, AUDIO_BLOCK * sizeof(int16_t));
    *next += AUDIO_BLOCK;
    return true;
}

size_t audio_record(int16_t *out, size_t max, volatile bool *keep_going)
{
    return audio_listen(max, keep_going, 0, store_block, &out);
}

void audio_play(const int16_t *pcm, size_t count, void (*on_level)(int percent))
{
    static int16_t block[AUDIO_BLOCK * CHANNELS];
    for (size_t i = 0; i < count; i += AUDIO_BLOCK) {
        size_t n = count - i < AUDIO_BLOCK ? count - i : AUDIO_BLOCK;
        memset(block, 0, sizeof(block));
        for (size_t j = 0; j < n; j++) {
            block[2 * j] = block[2 * j + 1] = pcm[i + j];
        }
        if (on_level) {
            on_level(audio_level(pcm + i, n));
        }
        esp_codec_dev_write(s_speaker, block, sizeof(block));
    }
    if (on_level) {
        on_level(0);
    }
}
