#!/bin/bash
# Make the build for the child: Ito voice and Wi-Fi, without anything for developers.
#   tools/child.sh build
#   tools/child.sh -p /dev/cu.usbmodem101 flash
# It has its own folder and settings, so developer settings cannot slip in.
set -e
cd "$(dirname "$0")/.."
export SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.ito;sdkconfig.wifi"
rm -f build/child/sdkconfig
exec tools/idf.sh -B build/child -D SDKCONFIG=build/child/sdkconfig "$@"
