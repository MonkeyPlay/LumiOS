#!/bin/bash
# Builds the test app:  build.sh [variant] [idf.py arguments]
#   build.sh               -> build/
#   build.sh smallcache    -> build_smallcache/   (also: qemu)
# Finds ESP-IDF the way tools/idf.sh of the main project does.
set -e
cd "$(dirname "$0")"
IDF_PATH="${IDF_PATH:-$HOME/esp/esp-idf}"
TOOLS="${IDF_TOOLS_PATH:-$HOME/.espressif}"
ENV_DIR="${IDF_PYTHON_ENV_PATH:-$(ls -d "$TOOLS"/python_env/idf5.5_py*_env 2>/dev/null | head -1)}"
[ -x "$ENV_DIR/bin/python3" ] || { echo "ESP-IDF v5.5 is not installed" >&2; exit 1; }
export IDF_PATH PATH="$ENV_DIR/bin:$PATH"
[ -f /etc/ssl/cert.pem ] && export SSL_CERT_FILE="${SSL_CERT_FILE:-/etc/ssl/cert.pem}"
. "$IDF_PATH/export.sh" >/dev/null

build=build defaults=sdkconfig.defaults
if [ -n "$1" ] && [ -f "sdkconfig.$1" ]; then
    build="build_$1" defaults="sdkconfig.defaults;sdkconfig.$1"
    shift
fi
[ $# -gt 0 ] || set -- build
exec idf.py -B "$build" -D SDKCONFIG="$PWD/$build/sdkconfig" -D SDKCONFIG_DEFAULTS="$defaults" "$@"
