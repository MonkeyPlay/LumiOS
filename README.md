# LumiOS
Interchangeable animated pets

Runs on the Waveshare ESP32-S3-Touch-AMOLED-1.75 (466x466 round touch display).

## Build and flash

Needs ESP-IDF v5.5.5. In a terminal at the project root:

```sh
python3 components/tts/fetch_voice.py            # once: downloads Pip's voice
components/stt/tools/fetch_model.sh              # once: downloads the speech recognition model
tools/idf.sh build
tools/flash_model.sh /dev/cu.usbmodem101         # once per board: writes the model
tools/idf.sh -p /dev/cu.usbmodem101 flash monitor   # Ctrl+] exits the monitor
```

If the board isn't detected, hold BOOT, tap RESET, then release BOOT.

Tap the face and Pip says a line. Hold it and speak while Pip looks at you with big eyes, then let go, and Pip repeats the words in its own voice. This all happens on the board, without Wi-Fi. Nothing is saved or sent in a normal build. Pip also reacts when it is picked up or shaken.

To show the recognised words on the screen and in the log while developing, delete `sdkconfig` and build with:

```sh
SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.dev" tools/idf.sh build
```

Delete `sdkconfig` again before making a normal build.

## Another voice

`main/voice.h` describes what a voice has to offer. The default is SVOX Pico. `sdkconfig.ito` selects [Ito](https://huggingface.co/lokutor-ai/ito) instead, read from the microSD card. Its code is GPL-3.0 and its voices are for non-commercial use only, so neither is in this repository and that build does not work without them.

## Talk with Pip (developer build)

Pip can answer through [Claude](https://platform.claude.com) or [DeepSeek](https://platform.deepseek.com) while it is connected to a computer by USB. Needs the developer build above. The computer runs a small relay:

```sh
tools/chat.sh /dev/cu.usbmodem101               # practice: canned answers, nothing leaves the computer
tools/chat.sh /dev/cu.usbmodem101 --claude      # real answers from Claude
tools/chat.sh /dev/cu.usbmodem101 --deepseek    # real answers from DeepSeek
```

Put the API key in `relay/keys.env`, which git ignores, as `CLAUDE_KEY=...` or `DEEPSEEK_KEY=...`. Or store it in the Mac's keychain, which is encrypted. The command asks for it without showing it:

```sh
security add-generic-password -a lumios -s lumios-claude -w      # or lumios-deepseek
```

Claude answers with `claude-opus-5-6`. Set `LUMIOS_MODEL` to use another model, such as the cheaper `claude-haiku-5-5`.

With real answers, the words Pip hears and the last three exchanges are sent to the chosen service as text. Sound never leaves the toy. LumiOS saves neither; the service's own privacy policy covers what it receives. Press Ctrl+C to take Pip offline, and it goes back to repeating what it hears.

## Talk with Pip over Wi-Fi

Without the cable, for a build with `sdkconfig.ito` and `sdkconfig.wifi` (the program is too big for the default voice's layout):

1. Create `wifi.env`, which git ignores, with `WIFI_NAME=...` and `WIFI_PASSWORD=...`. It must be a 2.4 GHz network. Put a name with a space at its start or end in "quotes".
2. Run `tools/wifi.sh PORT` once, with Pip on the USB cable. Pip keeps the settings in its own storage, unencrypted. `--forget` removes them.
3. Run `tools/chat.sh wifi`, with `--claude` or `--deepseek` for real answers, on a computer in the same network.

The computer calls out on the network and Pip opens one encrypted connection to it. Pip accepts only that computer's certificate, and the computer only Pip's token; both are made by `tools/wifi.sh` and kept in `relay/private/`. When the program stops, Pip repeats what it hears. Guest networks often keep devices apart, so that Pip and the computer cannot meet.

### Without a computer

Pip can also ask Claude directly:

1. In the Claude Console, make a workspace with a low monthly spending limit and a key in it, only for Pip.
2. Add `PIP_CLAUDE_KEY=...` to `relay/keys.env`, which git ignores.
3. Run `tools/wifi.sh PORT --direct`. To go back, run it without `--direct`.

Pip's storage is not encrypted, so someone with the toy and a cable could read this key. If the toy is lost, delete the key in the Console.

## Add a pet

1. Create `main/pets/<name>.c` and define a `pet_t` (see `main/pet.h`; `pip.c` is an example).
2. Declare it in `main/pet.h` and add the file to `main/CMakeLists.txt`.
3. Point `s_pet` in `main/main.c` at it.

The plan is in [docs/brief.md](docs/brief.md).
