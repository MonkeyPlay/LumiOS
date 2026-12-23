# tts

Offline English speech for the ESP32-S3: text in, 16 kHz 16-bit mono blocks out. The engine is SVOX Pico; the interface is [include/tts.h](include/tts.h).

## Voice data

The voice is not in git. This downloads it from a fixed commit, checks SHA-256 and writes `voice/voice.bin` (1,428,084 bytes):

```sh
python3 components/tts/fetch_voice.py
```

The same file works in two places:

| Source | Needs | PSRAM while open |
|---|---|---|
| `TTS_VOICE_PARTITION`, a flash partition of 0x15D000 bytes | 1.36 MB flash | 1.03 MB |
| `TTS_VOICE_FILE`, a path such as `/sdcard/voice.bin` | microSD mounted | 2.45 MB, plus 8 KB internal RAM while loading |

PSRAM is taken in single blocks of about 1.02 MB (engine) and 1.43 MB (voice from a file). `tts_close()` returns everything. The caller's task needs `TTS_STACK` bytes of stack.

## Playing and moving the mouth

```c
static bool on_pcm(const int16_t *pcm, size_t count, void *ctx)
{
    set_mouth(audio_rms(pcm, count) / 60); /* 0-100, as in audio_play() */
    audio_play(pcm, count, NULL);          /* blocks, which paces the speech */
    return !cancelled;
}
```

Blocks have `AUDIO_BLOCK` samples, so `audio_play()` pads only the last one. Close the mouth after `tts_speak()` returns.

## Tests

```sh
make -C components/tts/host test      # checks with address and undefined-behaviour sanitizers
make -C components/tts/host samples   # WAV files in samples/, needs numpy
```

`test_app/` measures time and memory on the board and plays nothing. Build it with ESP-IDF 5.5 set up as in `tools/idf.sh`.

## Licence

`pico/` is SVOX Pico, Copyright (C) 2008-2009 SVOX AG, Apache-2.0; the licence text is in [pico/NOTICE](pico/NOTICE). It and the voice files come from [DiUS/esp-picotts](https://github.com/DiUS/esp-picotts) at commit `4ff0437`. DiUS's own wrapper (also Apache-2.0) is not used.

Changed in `pico/`, each marked "LumiOS" in the source:

- `picopltf.h`: byte order comes from the compiler. On ESP-IDF the original took the chip for big endian, which broke `picopal_quick_exp()`.
- `picopam.c`: the table of pause weights was filled at the wrong index, so pause lengths depended on whatever was in memory.
- `picopr.c`: two work buffers are aligned.
- `picorsrc.c`, `picorsrc.h`: added `picorsrc_loadResourceFromMemory()`, which uses voice data in place.
