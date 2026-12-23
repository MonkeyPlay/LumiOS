#!/bin/bash
# Run idf.py with this project's ESP-IDF, whatever Python is the system default.
#   tools/idf.sh build
#   tools/idf.sh -p /dev/cu.usbmodem101 flash monitor
set -e
IDF_PATH="${IDF_PATH:-$HOME/esp/esp-idf}"
TOOLS="${IDF_TOOLS_PATH:-$HOME/.espressif}"
ENV_DIR="${IDF_PYTHON_ENV_PATH:-$(ls -d "$TOOLS"/python_env/idf5.5_py*_env 2>/dev/null | head -1)}"
[ -x "$ENV_DIR/bin/python3" ] || { echo "ESP-IDF v5.5 is not installed (see README.md)" >&2; exit 1; }
export IDF_PATH PATH="$ENV_DIR/bin:$PATH"
[ -f /etc/ssl/cert.pem ] && export SSL_CERT_FILE="${SSL_CERT_FILE:-/etc/ssl/cert.pem}"
. "$IDF_PATH/export.sh" >/dev/null
cd "$(dirname "$0")/.."
exec idf.py "$@"
