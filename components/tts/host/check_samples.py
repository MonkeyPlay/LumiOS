#!/usr/bin/env python3
"""Write the sample sentences to ../samples and check every WAV file.
Needs numpy. Run through: make -C host samples"""
import subprocess
import wave
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
TEXTS = {
    "sticker": "I made you a strawberry sticker",
    "whiskers": "I was just resting my whiskers",
    "for_me": "For me? What did you draw?",
}
# (pitch, speed): normal and 90% as Pip needs; the rest show the controls work
SETTINGS = [(100, 100), (100, 90), (100, 50), (100, 200), (80, 100), (125, 100), (150, 90)]
RATE = 16000


def pitch_hz(pcm):
    """Median pitch of the voiced parts, by autocorrelation."""
    found = []
    for at in range(0, len(pcm) - 1024, 320):
        x = pcm[at:at + 1024] - pcm[at:at + 1024].mean()
        if np.sqrt((x ** 2).mean()) < 800:
            continue
        ac = np.correlate(x, x, "full")[1023:]
        ac /= ac[0] * (1 - np.arange(1024) / 1024)
        lo, hi = RATE // 450, RATE // 70
        lag = lo + ac[lo:hi].argmax()
        # prefer the shortest period that fits almost as well
        for div in (4, 3, 2):
            short = lag // div
            if short >= lo and ac[short - 1:short + 2].max() > 0.9 * ac[lag]:
                lag = short
                break
        if ac[lag] > 0.6:
            found.append(RATE / lag)
    return float(np.median(found))


(ROOT / "samples/controls").mkdir(parents=True, exist_ok=True)
normal = {}
bad = 0
print(f"{'file':34}{'rate':>6}{'bits':>5}{'sec':>7}{'speech':>8}{'peak':>7}{'clip':>5}{'rms':>6}{'Hz':>6}")
for name, text in TEXTS.items():
    for pitch, speed in SETTINGS:
        folder = ROOT / "samples" / ("" if pitch == 100 and speed in (90, 100) else "controls")
        path = folder / f"{name}_pitch{pitch}_speed{speed}.wav"
        subprocess.run([ROOT / "host/build/say", ROOT / "voice/voice.bin", path,
                        str(pitch), str(speed), text], check=True)
        with wave.open(str(path)) as w:
            rate, bits, channels = w.getframerate(), w.getsampwidth() * 8, w.getnchannels()
            pcm = np.frombuffer(w.readframes(w.getnframes()), "<i2").astype(float)
        loud = np.flatnonzero(np.abs(pcm) > 200)
        speech = (loud[-1] - loud[0]) / RATE if len(loud) else 0
        clip = int((np.abs(pcm) >= 32700).sum())
        rms = np.sqrt((pcm ** 2).mean())
        hz = pitch_hz(pcm)
        ok = (rate, bits, channels) == (RATE, 16, 1) and clip == 0 and rms > 500 and 0.5 < speech < 8
        note = ""
        if (pitch, speed) == (100, 100):
            normal[name] = speech, hz
        else:
            note = f"  length x{speech / normal[name][0]:.2f}, pitch x{hz / normal[name][1]:.2f}"
        bad += not ok
        print(f"{path.name:34}{rate:6}{bits:5}{len(pcm) / RATE:7.2f}{speech:8.2f}"
              f"{np.abs(pcm).max():7.0f}{clip:5}{rms:6.0f}{hz:6.0f}{note}{'' if ok else '  FAIL'}")
raise SystemExit(f"{bad} files failed" if bad else 0)
