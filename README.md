# LumiOS
Interchangeable animated pets

Runs on the Waveshare ESP32-S3-Touch-AMOLED-1.75 (466x466 round touch display).

## Build and flash

Needs ESP-IDF v5.5.5. In a terminal at the project root:

```sh
python3 components/tts/fetch_voice.py            # once: downloads Pip's voice
tools/idf.sh build
tools/idf.sh -p /dev/cu.usbmodem101 flash monitor   # Ctrl+] exits the monitor
```

If the board isn't detected, hold BOOT, tap RESET, then release BOOT.

The current build is a hardware check: tap the face and Pip says a line, hold it to record (red ring), release to hear the recording. Nothing is saved or sent.

## Add a pet

1. Create `main/pets/<name>.c` and define a `pet_t` (see `main/pet.h`; `pip.c` is an example).
2. Declare it in `main/pet.h` and add the file to `main/CMakeLists.txt`.
3. Point `s_pet` in `main/main.c` at it.

The plan is in [docs/brief.md](docs/brief.md).
