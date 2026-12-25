#!/bin/bash
# Turn any film into one Pip can play. Needs ffmpeg (or FFMPEG=/path/to/ffmpeg).
#   tools/make_video.sh story.mp4 test.avi
#   tools/make_video.sh story.mp4 test.avi -ss 60 -t 30      30 s, from 1:00
# FPS=12 and QUALITY=6 (2 is best, 31 worst) can be changed. The sides are cut off to make a
# square, and the round screen hides the corners.
set -e
[ $# -ge 2 ] || { sed -n '2,7p' "$0" >&2; exit 1; }
IN=$1 OUT=$2
shift 2
exec "${FFMPEG:-ffmpeg}" -hide_banner -loglevel warning -y "$@" -i "$IN" \
    -map 0:v:0 -map '0:a:0?' -sn -dn \
    -vf "crop='min(iw,ih)':'min(iw,ih)',scale=464:464:flags=lanczos,setsar=1,fps=${FPS:-12}" \
    -c:v mjpeg -pix_fmt yuvj420p -q:v "${QUALITY:-6}" \
    -c:a pcm_s16le -ar 16000 -ac 1 -f avi "$OUT"
