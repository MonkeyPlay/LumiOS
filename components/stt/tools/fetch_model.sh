#!/bin/bash
# Downloads model.bin (13.8 MB, CC-BY-4.0) next to this component and checks it.
#   components/stt/tools/fetch_model.sh [target]
set -e
COMMIT=a714e4737d92f395e674d77728b082a8579e6de6
SHA256=40456db6a23639066925aa22ea15b8b549c2a52be58b8ca58b9ad9dc5650af77
target="${1:-$(cd "$(dirname "$0")/.." && pwd)/model.bin}"

check() { echo "$SHA256  $1" | shasum -a 256 -c - >/dev/null 2>&1; }

if [ -f "$target" ] && check "$target"; then
    echo "$target is already there"
    exit 0
fi
part="$target.part"
trap 'rm -f "$part"' EXIT
curl -fL --retry 3 -o "$part" "https://raw.githubusercontent.com/lspr98/conformer-stt-s3/$COMMIT/checkpoints/model.bin"
check "$part" || { echo "checksum mismatch, nothing was saved" >&2; exit 1; }
mv "$part" "$target"
echo "saved $target"
