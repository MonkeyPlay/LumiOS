#!/bin/bash
# Write the 13.8 MB speech recognition model to the board. Needed once, and again only
# if the `model` line in partitions.csv moves or another project overwrote it.
#   tools/flash_model.sh /dev/cu.usbmodem101
set -e
cd "$(dirname "$0")/.."
PORT="${1:?usage: tools/flash_model.sh PORT}"
MODEL=components/stt/model.bin
[ -f "$MODEL" ] || components/stt/tools/fetch_model.sh
OFFSET="$(awk -F, '$1 == "model" { gsub(/ /, "", $4); print $4 }' partitions.csv)"
PY="$(ls "$HOME"/.espressif/python_env/idf5.5_py*_env/bin/python3 | head -1)"
exec "$PY" -m esptool --chip esp32s3 -p "$PORT" -b 921600 write_flash "$OFFSET" "$MODEL"
