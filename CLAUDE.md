# LumiOS

Firmware for a palm-sized electronic pet for a child. The round screen is the pet's face. The first character is River, a sleepy capybara. The user renamed it from Pip on 2026-12-25: the code, files and these notes still say Pip, but whatever the child hears or Claude is told must say River. The full brief is in [docs/brief.md](docs/brief.md); its milestones set the order of work.

## Commands

```sh
python3 components/tts/fetch_voice.py             # once: the build needs voice.bin
components/stt/tools/fetch_model.sh               # once: speech recognition model
tools/flash_model.sh /dev/cu.usbmodem101          # once per board, or if the model partition moves
tools/idf.sh build                                # always use this, not a bare idf.py
tools/idf.sh -p /dev/cu.usbmodem101 flash monitor
tools/child.sh -p /dev/cu.usbmodem101 flash       # the build for the child: Ito voice, Wi-Fi, nothing for developers
tools/wifi.sh /dev/cu.usbmodem101                 # once: give Pip the network in wifi.env
tools/chat.sh wifi                                # conversation over Wi-Fi; --claude or --deepseek for real answers
tools/chat.sh /dev/cu.usbmodem101 --show          # developer build: conversation with canned answers; --claude or --deepseek for real ones
relay/.venv/bin/python relay/test_relay.py             # after tools/chat.sh has run once
~/.espressif/python_env/idf5.5_py*_env/bin/python3 tools/board_log.py /dev/cu.usbmodem101 15
```

`tools/idf.sh` picks ESP-IDF's own Python and certificates. A bare `idf.py` breaks when the Mac's default Python changes.

## Working as supervisor

The main session is the supervisor. It plans, hands work to the agents in `.claude/agents/`, checks what comes back, and talks to the user.

| Agent | Work | Model |
|---|---|---|
| speech-engineer | speech recognition and synthesis | opus |
| firmware-engineer | state machine, audio, power, SD, NFC, Wi-Fi | opus |
| character-designer | faces, animation, moods | sonnet |
| relay-developer | HTTPS relay and mock | sonnet |
| board-tester | flashing and measuring on the board | sonnet |
| researcher | datasheets, versions, licences | haiku |
| reviewer | independent review before a milestone is merged | opus |

- Do small jobs directly. Delegate when the work is self-contained and sizeable, or can run alongside other work.
- Give each agent its goal, the files it owns, what is already known, and what counts as done.
- There is one board: only one agent uses the serial port at a time.
- Agents working at the same time must own different files, or use separate git worktrees.
- Read the evidence (log lines, build output) before reporting an agent's result as fact.

## Board

Waveshare ESP32-S3-Touch-AMOLED-1.75: ESP32-S3, 16 MB flash, 8 MB octal PSRAM. ESP-IDF v5.5.5, LVGL 9.4, board package `waveshare/esp32_s3_touch_amoled_1_75` 3.0.2 (BSP).

| Part | Pins and address |
|---|---|
| Display CO5300, QSPI | D0-D3 4-7, CLK 38, CS 12, RST 39, TE 13 |
| Touch CST9217 | I2C 0x5A, RST 40, INT 11 |
| I2C bus | SDA 15, SCL 14 |
| I2S audio | MCLK 42, BCLK 9, LRCK 45, out 8, in 10 |
| Speaker codec ES8311, amplifier | I2C 0x18, enable 46 |
| Microphones ES7210 | I2C 0x40 |
| microSD, 1-bit | CMD 1, CLK 2, D0 3 |
| Motion QMI8658 / clock PCF85063 / power AXP2101 / expander TCA9554 | I2C 0x6B / 0x51 / 0x34 / 0x20 |
| Free header pins | 16, 17, 18, 43, 44 |

GPIO19 and 20 are USB: never reuse them. Speaker and microphones share one I2S clock, so they must run at the same sample rate (16 kHz).

## Code

- `main/main.c`: startup and the interaction loop.
- `main/audio.c`: recording and playback. `main/selftest.c`: hardware checks, logged as `SELFTEST` lines, only in the developer build: they use the microphone without the listening face.
- `components/stt`: Conformer speech recognition, read from the `model` flash partition, which model.bin fills exactly. Moving it in `partitions.csv` means flashing the model again.
- `sdkconfig.dev`: developer build that shows and logs the transcript. Never use it for the child's toy.
- `main/chat.c`: conversation over the USB cable, only with `CONFIG_LUMIOS_CHAT_USB` (developer build) and while `tools/chat.sh` runs. `relay/claude.py` calls Claude; `relay/relay.py` calls DeepSeek, checks requests and answers and holds the prompt; `relay/usb.py` is the cable link.
- `main/voice.h`: what a voice offers. `main/voice_pico.c` is the default; `ito/voice.c` is used with `sdkconfig.ito`, which also switches to `partitions_ito.csv`. It loads `ito/female4.bin` (3.2 MB) from the microSD card into PSRAM at startup.
- `main/net.c`: Wi-Fi and its stored settings, with `sdkconfig.wifi`. Fits only in the Ito build. Lowest free internal RAM measured with it: 8 KB.
- `main/link.c`: the encrypted connection to `relay/wifi.py`, with the same lines as the USB cable. `main/claude.c` is used instead if Pip was given a key: it asks Claude directly, and `main/reply.c` checks the answers like the relay does.
- `relay/pip.txt`: Pip's rules for Claude, used by the relay and built into the firmware. The request in `main/chat.c` must match `relay/claude.py`.
- `wifi.env`, `relay/private/` and `main/lines_local.h` (lines with names) are private and ignored by git. Never print or commit them.
- `main/speech_gate.c`: passes only speech to the recogniser, since the wait grows with what it gets. Host test in `main/host_test/`.
- `main/motion.c`: reads the motion sensor; `main/moves.c` tells from it whether Pip was picked up or shaken. Limits are at its top, host test in `main/host_test/`.
- `main/power.c`: reads the battery from the AXP2101 after each interaction; `main/battery.c` decides when Pip asks to be plugged in (15, 10 and 5%), host test in `main/host_test/`. The chip charges by itself, at its start values of 200 mA and 4.2 V; the battery is a PKCELL 503035, 3.7 V, 500 mAh. Its plug was wired the wrong way round for this board: check plus and minus on any new battery.
- `main/pets/glass.c`: the face looks like domed glass, and its six window reflections show the battery (`battery_tick()` in `main/main.c`, every 2 s). They are hidden while Pip listens and thinks, move while it charges and rests, and one red pane means low. It takes about 200 KB of PSRAM; the lowest free amount measured with it is 119 KB. The rim is drawn by the screen itself: with one object per strip, internal RAM ran short and parts of the face were not drawn while Pip listened.
- `main/nap.c`: the screen fades to 20% after 30 s without use. On battery only, Pip then says that it takes a nap and the screen goes off after 3 minutes (`nap_tick()` in `main/main.c`), and after 10 minutes `main/deep_sleep.c` switches nearly everything off. Host test in `main/host_test/`. Only a touch (GPIO11) ends deep sleep, by a restart of about 8 s. The motion sensor could too (INT2 is GPIO21), but a bag would then wake Pip all the time. `CONFIG_LUMIOS_NAP_TEST` does it all in a minute while plugged in; the USB port is gone during deep sleep.
- `main/sounds.c`: sounds that must play at once, in Pip's voice, 20% slower than speech. Made once and kept on the memory card in `pip/`; raise `VERSION` there if the voice changes. The reactions and waiting sounds are held in PSRAM. The openings ("Ooh!", "Oh no!") are read when needed, because all of them together leave the voice without memory. The Ito voice spells out words without vowels such as "Mmm". The "hmmm?" when Pip is picked up is a public domain recording in `main/hmm.h`.
- `nudge()` in `main/main.c`: after an answer from Claude, Pip goes on by itself if nobody touches it for 8 s, at most twice, and not after a goodbye. It sends `CHAT_QUIET` instead of words, which `relay/pip.txt` explains to Claude.
- The sounds after the child has talked ("Aha!") play before the words are known, so they must not agree to anything, such as "Absolutely!".
- `main/video.c`: plays a film with sound from the memory card, only in the test build (`tools/video.sh`): a tap plays `video/test.avi`, a touch stops it. `tools/make_video.sh` converts a film (MJPEG, 464 x 464, 16 kHz mono sound), `tools/send_video.py` sends it over USB. Measured on the board with Ito and Wi-Fi: 24 pictures a second, 31 ms to draw one. It uses `s_fast` and `s_big`, and takes the two 8 KB pieces the face is drawn through before anything else: otherwise parts of the face are missing afterwards. File names on the card are 8.3.
- `main/openers.h`: Claude begins its answer with one of these, and Pip plays it at once while the voice makes the rest. The list in `relay/pip.txt` must be the same; `relay/test_relay.py` checks it.
- `recognise()` in `main/main.c`: listening runs on its own task, and recognising starts at the first pause while the face is still held (`stt_try()`). If more is said, it stops and starts again with everything.
- `main/display.c`: starts the screen. Do not go back to `bsp_display_start()`: its redraws need up to 47 KB of internal RAM and fail while the recogniser is open.
- `components/tts`: SVOX Pico, read from the `voice` flash partition. The default voice, but the user finds it too robotic.
- `main/pet.h`: the interface every pet implements. `main/pets/`: one file per pet.

Rules that are easy to break:

- LVGL is not thread safe. Outside LVGL callbacks, wrap every `lv_` and pet call in `bsp_display_lock(-1)` / `bsp_display_unlock()`.
- `bsp_display_lock()` returns `esp_err_t`, so success is 0, not true.
- Internal RAM is the scarce resource. Put audio and models in PSRAM with `heap_caps_malloc(..., MALLOC_CAP_SPIRAM)`, and log memory before and after each speech phase.
- Listening, transcribing and speaking run one after another, and each returns its memory.
- The recogniser and the Ito voice share one 64 KB internal block, `s_fast` in `main/main.c`, kept from startup. Do not take it per use: small blocks that are kept split the internal RAM, and then holding the face does not start listening.
- The recogniser and the voice also share one PSRAM block, `s_big`. Without it, a connection made while Pip listens can split the memory, and Pip then understands nothing until it restarts.
- Drawing slows recognition: keep the thinking face nearly still. The change back from the big eyes costs about 0.5 s.
- Do not restart the board over USB right after flashing: USB can then stay silent until it is unplugged.
- Pictures must be RGB565A8, RGB565 or A8 (`pack()` in `pip.c`): the other drawing routines are left out to save 76 KB of internal RAM.
- `sdkconfig` is generated. Change `sdkconfig.defaults`, then delete `sdkconfig` and rebuild.

## Privacy and safety

- Microphone audio never leaves the toy. Only text goes to the relay.
- Never save or log audio or transcripts. The on-screen transcript is for developer builds only.
- The microphone runs only while the face is held, and the listening face (big eyes, white arcs) must show whenever it is on, and only then. The user chose it instead of a red ring on 2026-12-23.
- The DeepSeek key lives on the relay, never in firmware or git. The user allowed one exception on 2026-12-23: Pip may keep a Claude key of its own, with a low spending limit, in its settings storage. Never put the key from the relay on the toy.
- Online conversation is off until an adult turns it on.

## Licences

- Conformer engine ([conformer-stt-s3](https://github.com/lspr98/conformer-stt-s3)): Apache-2.0, weights CC-BY-4.0. SVOX Pico: Apache-2.0. Both can be used with their notices kept.
- [esp_ai](https://github.com/iamankushpandit/esp_ai) wrapper code is GPL-3.0. Read it for ideas; do not copy it unless the user decides LumiOS should be GPL.
- Oído: code GPL-3.0, models non-commercial. Ask the user before using it.
- Ito voice: code GPL-3.0, voices non-commercial. The user chose it on 2026-12-23 for personal use only. It is the female voice at 1.25 times the pitch (24 kHz audio at 30 kHz), 10% slower, with 1.6 times the melody swing and a rising end, at volume 97. The code is in `ito/`, which git ignores because the GPL would then cover this public repository. Its files need the user's own Hugging Face login and must never be committed.

## Reporting

Label results as measured on the board, simulated, or estimated. Ask the user to check anything that has to be seen or heard.
