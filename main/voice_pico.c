#include "voice.h"

#include "tts.h"

#define PITCH 100
#define SPEED 90

static int s_speed = SPEED;

typedef struct {
    voice_pcm_cb_t on_pcm;
    void *ctx;
} sink_t;

static bool on_block(const int16_t *pcm, size_t count, void *ctx)
{
    sink_t *sink = ctx;
    sink->on_pcm(pcm, count, sink->ctx);
    return true;
}

bool voice_init(void *fast, size_t fast_size, void *big, size_t big_size)
{
    return true;
}

void voice_prepare(void) {} /* it starts at once */
void voice_cancel(void) {}

void voice_speed(int percent)
{
    s_speed = SPEED * percent / 100;
}

const char *voice_say(const char *text, voice_pcm_cb_t on_pcm, void *ctx)
{
    sink_t sink = {on_pcm, ctx};
    tts_t *tts;
    tts_result_t result = tts_open(TTS_VOICE_PARTITION, "voice", &tts);
    if (result == TTS_OK) {
        result = tts_speak(tts, text, PITCH, s_speed, on_block, &sink);
        tts_close(tts);
    }
    return tts_result_name(result);
}

void voice_live(bool live)
{
}
