/* Write speech to a WAV file: say VOICE.bin OUT.wav PITCH SPEED TEXT */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tts.h"

static bool on_pcm(const int16_t *pcm, size_t count, void *ctx)
{
    return fwrite(pcm, 2, count, ctx) == count;
}

int main(int argc, char **argv)
{
    if (argc != 6) {
        fprintf(stderr, "usage: say VOICE.bin OUT.wav PITCH SPEED TEXT\n");
        return 2;
    }
    tts_t *tts;
    tts_result_t result = tts_open(TTS_VOICE_FILE, argv[1], &tts);
    FILE *f = result == TTS_OK ? fopen(argv[2], "wb") : NULL;
    if (f) {
        fseek(f, 44, SEEK_SET);
        result = tts_speak(tts, argv[5], atoi(argv[3]), atoi(argv[4]), on_pcm, f);
        uint32_t bytes = (uint32_t)ftell(f) - 44;
        struct {
            char riff[4]; uint32_t size; char wave_fmt[8]; uint32_t fmt_size;
            uint16_t format, channels; uint32_t rate, byte_rate; uint16_t align, bits;
            char data[4]; uint32_t data_size;
        } h = {"RIFF", 36 + bytes, "WAVEfmt ", 16, 1, 1, TTS_RATE, TTS_RATE * 2, 2, 16, "data", bytes};
        memcpy(h.riff, "RIFF", 4);
        fseek(f, 0, SEEK_SET);
        fwrite(&h, 44, 1, f);
        fclose(f);
    }
    tts_close(tts);
    if (result != TTS_OK || !f) {
        fprintf(stderr, "%s\n", tts_result_name(result));
        return 1;
    }
    return 0;
}
