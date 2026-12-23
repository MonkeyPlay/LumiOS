#!/bin/bash
# Makes test clips with the voices of macOS and packs them for the test app's "clips"
# partition:  clips/clips.bin. More WAV files (16 kHz, 16 bit, mono) can be put into
# clips/; clips/name.txt holds the expected words.
set -e
cd "$(dirname "$0")/.."
mkdir -p clips
make_clip() { # name voice text
    [ -f "clips/$1.wav" ] || say -v "$2" -o "clips/$1.wav" --file-format=WAVE --data-format=LEI16@16000 "$3"
    echo "$3" >"clips/$1.txt"
}
make_clip 1_whiskers   Karen    "I was just resting my whiskers"
make_clip 2_sticker    Daniel   "I made you a strawberry sticker"
make_clip 3_play       Karen    "Hello Pip, do you want to play with me"
make_clip 4_story      Samantha "Can you tell me a story about a sleepy bear who lost his blanket in the forest"
make_clip 5_school     Daniel   "My teacher said we can bring one small toy to school tomorrow so I want to bring you and show everyone how you sleep"
python3 -I tools/pack_clips.py clips/clips.bin clips/*.wav
