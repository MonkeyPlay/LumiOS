"""Restart Pip and send a film to its memory card, for the test build (tools/video.sh).

Usage: send_video.py PORT FILM.avi [SECONDS] [--no-reset]     then shows the log until the
film was played, at most SECONDS (60)
Run with ESP-IDF's Python (it needs pyserial). Replaces video/test.avi on the card.
"""
import sys
import time
import zlib

import serial

args = [a for a in sys.argv[1:] if not a.startswith("--")]
port, name = args[:2]
seconds = float(args[2]) if len(args) > 2 else 60
with open(name, "rb") as f:
    film = f.read()
s = serial.Serial(port, 115200, timeout=0.2, write_timeout=20)
if "--no-reset" not in sys.argv:  # right after flashing, Pip restarts by itself
    s.dtr = False
    s.rts = True
    time.sleep(0.2)
    s.rts = False
sent, seen, end = False, b"", time.time() + 20
while time.time() < end:
    try:
        got = s.read(4096)
        sys.stdout.write(got.decode(errors="replace"))
        sys.stdout.flush()
        seen = (seen + got)[-4096:]
        if sent and (b"film test done" in seen or b"NOT stored" in seen):
            end = min(end, time.time() + 2)
        if not sent and b"send a film now" in seen:
            s.write(b"\n@FILM %d %08x\n" % (len(film), zlib.crc32(film)))
            time.sleep(0.3)
            for i in range(0, len(film), 16384):
                s.write(film[i:i + 16384])
                answer, limit = b"", time.time() + 5
                while b"@MORE" not in answer:
                    answer += s.read(max(1, s.in_waiting))
                    if time.time() > limit:
                        sys.exit("Pip stopped taking the film: " + answer.decode(errors="replace"))
            seen = b""
            sent, end = True, time.time() + seconds
    except serial.SerialTimeoutException:
        sys.exit("Pip stopped taking the film.")
    except (serial.SerialException, OSError):  # USB drops out while the chip restarts
        time.sleep(0.3)
        try:
            s = serial.Serial(port, 115200, timeout=0.2, write_timeout=20)
        except serial.SerialException:
            pass
if not sent:
    sys.exit("Pip did not ask for a film: is the test build on it?")
