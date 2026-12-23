# stt: speech to text on the toy

English, 16 kHz mono in, lower-case text without punctuation out, up to 8.28 s per utterance. The interface is [include/stt.h](include/stt.h); licences and changes to the original are in [NOTICE.md](NOTICE.md).

```c
stt_config_t config = STT_CONFIG_DEFAULT();   // partition "model"; or .source = STT_MODEL_FILE, .location = "/sdcard/stt/model.bin"
stt_handle_t stt;
stt_err_t err = stt_open(&config, &stt);      // when recording starts
stt_push(stt, block, 320);                    // every 20 ms
stt_transcribe(stt, text, sizeof(text), &stats);
stt_close(stt);
```

- `stt_transcribe()` blocks for seconds and needs about 4 KB of stack. The main task's default of 3.5 KB is too small.
- Call it on the other core than `helper_core`. Keep `helper_priority` below the audio and display tasks.
- The component logs nothing, and clears the recording after each utterance.

## Memory

| | Partition | File |
|---|---|---|
| Internal RAM, default | 69.6 KB (one 64 KB block, 4 KB stack) | 81.9 KB (also 8 KB buffer, 4 KB stack) |
| Internal RAM, smallest | 36.9 KB (`sram_bytes` 32 KB) | 49.2 KB |
| PSRAM for 8.28 s | 2.68 MB | 4.62 MB |
| PSRAM for 5.04 s | 1.51 MB | 3.45 MB |

The size of the internal block changes the speed, not the text. If 64 KB are not free, try again with 48 or 32 KB.

## Tests

```sh
tools/fetch_model.sh     # once, 13.8 MB
tools/make_clips.sh      # once, needs macOS
host/run_tests.sh        # on the computer
```

The board test is `test_app`. It replaces the LumiOS firmware until that is flashed again.

```sh
test_app/build.sh -p PORT flash
~/.espressif/python_env/idf5.5_py*_env/bin/python3 -m esptool --chip esp32s3 -p PORT -b 921600 write_flash \
    0x110000 model.bin 0xf10000 clips/clips.bin
test_app/build.sh -p PORT monitor          # results start with STTTEST, the last line is "done"
```

`test_app/build.sh smallcache ...` does the same with smaller CPU caches, `qemu` builds for Espressif's emulator. For the file source, put `model.bin` on a FAT32 card as `stt/model.bin`.
