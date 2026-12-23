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

## From scores to text

The model scores 1024 pieces of words every 40 ms. Its best guess alone often is not a word ("wistors", "strawry"), although the right word scores only slightly worse. The decoder in [src/stt_decoder.cpp](src/stt_decoder.cpp) therefore keeps 24 candidate sentences and prefers those made of the 10,000 words in `src/stt_lm.bin`, in a likely order (50,000 word pairs).

- Other words are still possible, but need clearer speech. Put names into `extra_words` of the configuration, for example `"pip lumi emma"`; the default is `STT_EXTRA_WORDS`.
- The list leaves out offensive words. Clearly spoken ones can still come through as unknown words, so the text is not filtered.
- `.decoder = STT_DECODER_GREEDY` gives the best guess alone, for comparison.
- If the decoder cannot run, the text comes from the best guess alone.

Word error rate, computer voices, measured on a Mac:

| | Greedy | Beam |
|---|---|---|
| Development set (64 sentences, 192 clips): clean | 34.3% | 24.8% |
| simulated room | 38.5% | 27.5% |
| strong noise | 51.3% | 39.4% |
| Test set (8 sentences, 32 clips): clean | 14.4% | 5.9% |
| simulated room | 12.2% | 9.6% |
| strong noise | 22.9% | 16.5% |

The weights in `src/stt_decoder.h` were tuned on the development set ([tools/dev_sentences.txt](tools/dev_sentences.txt)), so only the test set is independent, and it is small. It was looked at once before the children's stories were added to the word list, so its numbers may be slightly too good. Neither contains a real child's voice.

The word list costs 293 KB of flash. The decoder uses 3.3 KB of the internal block and up to 20 KB of the PSRAM work area, both already there, and 3 KB more PSRAM for the extra words. Its time on the toy is not measured yet: `decode_ms` in the statistics, estimated at 50 to 100 ms for 4 s of audio.

`tools/build_lm.sh` makes `src/stt_lm.bin` again.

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
