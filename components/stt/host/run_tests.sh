#!/bin/bash
# Host tests with the real model:  host/run_tests.sh   (needs model.bin; clips are optional)
set -eo pipefail
cd "$(dirname "$0")/.."
[ -f model.bin ] || tools/fetch_model.sh
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
host/build.sh "$work/plain"
"$work/plain/decoder_test"
"$work/plain/stt_test" model.bin "$work"
host/build.sh "$work/asan" -fsanitize=address,undefined -fno-sanitize-recover=all
"$work/asan/decoder_test"
"$work/asan/stt_test" model.bin "$work" | tail -1
if ls clips/*.wav >/dev/null 2>&1; then
    host/build.sh "$work/tsan" -fsanitize=thread
    for source in "" "-f"; do
        "$work/tsan/stt_cli" $source model.bin clips/*.wav
    done
fi
