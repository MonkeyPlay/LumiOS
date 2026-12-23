#!/usr/bin/env python3
"""Download the en-US Pico voice, check it, and pack it into voice/voice.bin.

The same voice.bin goes into a flash partition or onto the microSD card.
Usage: python3 components/tts/fetch_voice.py
"""
import hashlib
import struct
import sys
import urllib.request
import zlib
from pathlib import Path

COMMIT = "4ff043750e937587194a5cfc7c8b1bfe494183ae"
BASE = f"https://raw.githubusercontent.com/DiUS/esp-picotts/{COMMIT}/pico/"
FILES = {
    "lang/en-US_ta.bin": "3a2a4d23de2a44dbbff50f69dcb9486be53b6d0a871d77cdc35f45c3e25e82aa",
    "lang/en-US_lh0_sg.bin": "d6946526696d9eb085f7b23b1fbdf7a9986caca658b645e9eb73c6514fd4789d",
}
OUT = Path(__file__).resolve().parent / "voice"


def fetch(name, want):
    path = OUT / Path(name).name
    if path.exists() and hashlib.sha256(path.read_bytes()).hexdigest() == want:
        return path.read_bytes()
    with urllib.request.urlopen(BASE + name, timeout=60) as reply:
        data = reply.read()
    got = hashlib.sha256(data).hexdigest()
    if got != want:
        sys.exit(f"{name}: SHA-256 is {got}, expected {want}")
    path.write_bytes(data)
    return data


OUT.mkdir(exist_ok=True)
ta, sg = (fetch(name, sha) for name, sha in FILES.items())
body = ta + sg
image = struct.pack("<8sIII", b"LVOICE1", len(ta), len(sg), zlib.crc32(body)) + body
(OUT / "voice.bin").write_bytes(image)
print(f"{OUT / 'voice.bin'}: {len(image)} bytes, SHA-256 {hashlib.sha256(image).hexdigest()}")
