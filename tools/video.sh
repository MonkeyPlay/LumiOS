#!/bin/bash
# The build for trying a film: like the child's build, but a tap plays /sdcard/video/test.avi
# and a touch stops it. Not for the child.
#   tools/video.sh build
#   tools/video.sh -p /dev/cu.usbmodem101 flash
set -e
cd "$(dirname "$0")/.."
export SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.ito;sdkconfig.wifi;sdkconfig.video"
rm -f build/video/sdkconfig
exec tools/idf.sh -B build/video -D SDKCONFIG=build/video/sdkconfig "$@"
