#!/bin/bash
# Give Pip the Wi-Fi settings from wifi.env over the USB cable (once, or after a change).
#   tools/wifi.sh PORT             send them; Pip keeps them in its own storage
#   tools/wifi.sh PORT --forget    remove them from Pip
# wifi.env, which git ignores, holds WIFI_NAME=... and WIFI_PASSWORD=...
set -e
cd "$(dirname "$0")/.."
. tools/relay_env.sh
exec "$PY" relay/set_up_wifi.py "$@"
