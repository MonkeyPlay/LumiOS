#!/bin/bash
# Makes src/stt_lm.bin again. Only needed to change the word list or language model; the file
# is in git. Downloads 67 MB into a folder that is kept if you name one.
#   components/stt/tools/build_lm.sh [folder]
# Tatoeba replaces its export every week, so the result differs a little each time.
set -e
cd "$(dirname "$0")/.."
if [ -n "$1" ]; then
    mkdir -p "$1"; work="$1"
else
    work="$(mktemp -d)"; trap 'rm -rf "$work"' EXIT
fi
STORIES=https://huggingface.co/datasets/roneneldan/TinyStories/resolve/f54c09fd23315a6f9c86f9dc80f725de7d8f9c64
BLOCKED=https://raw.githubusercontent.com/LDNOOBW/List-of-Dirty-Naughty-Obscene-and-Otherwise-Bad-Words/5faf2ba42d7b1c0977169ec3611df25a3c08eb13/en
fetch() { [ -f "$work/$1" ] || { curl -fL --retry 3 -o "$work/$1.part" "$2"; mv "$work/$1.part" "$work/$1"; }; }
fetch eng_sentences.tsv.bz2 https://downloads.tatoeba.org/exports/per_language/eng/eng_sentences.tsv.bz2
fetch TinyStories-valid.txt "$STORIES/TinyStories-valid.txt"
fetch TinyStoriesV2-GPT4-valid.txt "$STORIES/TinyStoriesV2-GPT4-valid.txt"
fetch blocked.txt "$BLOCKED"
python3 -I tools/build_lm.py "$work/eng_sentences.tsv.bz2" "$work/TinyStories-valid.txt,$work/TinyStoriesV2-GPT4-valid.txt" \
    "$work/blocked.txt,tools/lm_blocked.txt" tools/dev_sentences.txt src/stt_lm.bin
