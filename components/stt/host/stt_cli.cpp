// Transcribes WAV files on the computer with the same code as on the toy, except for the
// SIMD kernels.   stt_cli [-f] [-s sram_kb] [-d] model.bin a.wav ...   (-d: greedy decoder)
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include <stt.h>

static bool ReadWav(const char *path, std::vector<int16_t> &audio)
{
    FILE *file{fopen(path, "rb")};
    if (file == nullptr)
        return false;
    std::vector<uint8_t> data(8 << 20);
    data.resize(fread(data.data(), 1, data.size(), file));
    fclose(file);
    if (data.size() < 44 || memcmp(data.data(), "RIFF", 4) != 0)
        return false;
    size_t position{12};
    while (position + 8 <= data.size())
    {
        uint32_t length;
        memcpy(&length, &data[position + 4], 4);
        if (memcmp(&data[position], "fmt ", 4) == 0)
        {
            const uint8_t expected[]{1, 0, 1, 0, 0x80, 0x3e, 0, 0}; // PCM, mono, 16000 Hz
            if (memcmp(&data[position + 8], expected, sizeof(expected)) != 0)
                return false;
        }
        if (memcmp(&data[position], "data", 4) == 0)
        {
            length = std::min<size_t>(length, data.size() - position - 8);
            audio.resize(length / 2);
            memcpy(audio.data(), &data[position + 8], audio.size() * 2);
            return true;
        }
        position += 8 + length;
    }
    return false;
}

int main(int argc, char **argv)
{
    stt_config_t config = STT_CONFIG_DEFAULT();
    int i{1};
    for (; i < argc && argv[i][0] == '-'; i++)
    {
        if (strcmp(argv[i], "-f") == 0)
            config.source = STT_MODEL_FILE;
        else if (strcmp(argv[i], "-s") == 0 && i + 1 < argc)
            config.sram_bytes = atoi(argv[++i]) * 1024;
        else if (strcmp(argv[i], "-g") == 0 && i + 1 < argc)
            config.input_gain = atof(argv[++i]);
        else if (strcmp(argv[i], "-d") == 0)
            config.decoder = STT_DECODER_GREEDY;
    }
    if (i + 1 >= argc)
    {
        fprintf(stderr, "usage: stt_cli [-f] [-s sram_kb] [-g gain] [-d] model.bin a.wav ...\n");
        return 2;
    }
    config.location = argv[i++];
    stt_handle_t h;
    stt_err_t err{stt_open(&config, &h)};
    if (err != STT_OK)
    {
        fprintf(stderr, "open: %s\n", stt_err_name(err));
        return 1;
    }
    for (; i < argc; i++)
    {
        std::vector<int16_t> audio;
        if (!ReadWav(argv[i], audio))
        {
            fprintf(stderr, "%s: not a 16 kHz mono 16 bit WAV file\n", argv[i]);
            continue;
        }
        for (size_t p = 0; p < audio.size();)
        {
            const size_t n{std::min<size_t>(320, audio.size() - p)};
            err = stt_push(h, &audio[p], n);
            if (err == STT_ERR_FULL)
                break;
            if (err == STT_ERR_OVERRUN)
                std::this_thread::sleep_for(std::chrono::microseconds(200));
            else
                p += n;
        }
        char text[STT_TEXT_MAX];
        stt_stats_t t;
        err = stt_transcribe(h, text, sizeof(text), &t);
        printf("%s audio=%ums rms=%u peak=%u sram=%u psram=%u %s |%s\n", argv[i], t.audio_ms, t.audio_rms, t.audio_peak,
               t.sram_peak, t.psram_peak, stt_err_name(err), text);
    }
    stt_close(h);
}
