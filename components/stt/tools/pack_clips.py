#!/usr/bin/env python3
"""Packs WAV files for the test app: pack_clips.py out.bin a.wav ...

File: "STTCLIPS", u32 count, then per clip u32 offset, u32 samples, char expected[120].
"""
import pathlib
import struct
import sys
import wave

LIMIT = 0xF0000  # size of the clips partition

out, paths = sys.argv[1], sys.argv[2:]
offset = 12 + 128 * len(paths)
header, audio = b"STTCLIPS" + struct.pack("<I", len(paths)), b""
for path in paths:
    with wave.open(path) as w:
        if (w.getframerate(), w.getnchannels(), w.getsampwidth()) != (16000, 1, 2):
            sys.exit(f"{path}: not 16 kHz mono 16 bit")
        pcm = w.readframes(w.getnframes())
    text = pathlib.Path(path).with_suffix(".txt")
    expected = text.read_text().strip().encode()[:119] if text.exists() else b""
    header += struct.pack("<II120s", offset + len(audio), len(pcm) // 2, expected)
    audio += pcm
data = header + audio
if len(data) > LIMIT:
    sys.exit(f"{len(data)} bytes do not fit into the {LIMIT} byte partition")
pathlib.Path(out).write_bytes(data)
print(f"{out}: {len(paths)} clips, {len(data)} bytes")
