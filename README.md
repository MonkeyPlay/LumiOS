# LumiOS
Interchangeable animated pets

Runs on the Waveshare ESP32-S3-Touch-AMOLED-1.75 (466x466 round touch display).

## Build and flash

Needs ESP-IDF v5.5.5. In a terminal at the project root:

```sh
source ~/esp/esp-idf/export.sh
idf.py build
idf.py flash monitor   # Ctrl+] exits the monitor
```

If the board isn't detected, hold BOOT, tap RESET, then release BOOT.

## Add a pet

1. Create `main/pets/<name>.c` and define a `pet_t` (see `main/pet.h`; `lumi.c` is an example).
2. Declare it in `main/pet.h` and add the file to `main/CMakeLists.txt`.
3. Point `s_pet` in `main/main.c` at it.
