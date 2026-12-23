"""Restart the board and print its log for a few seconds.

Usage: board_log.py PORT [SECONDS] [--no-reset]
Run with ESP-IDF's Python (it needs pyserial).
"""
import sys
import time

import serial

args = [a for a in sys.argv[1:] if not a.startswith("--")]
port, seconds = args[0], float(args[1]) if len(args) > 1 else 15
s = serial.Serial(port, 115200, timeout=0.2)
if "--no-reset" not in sys.argv:
    s.dtr = False
    s.rts = True
    time.sleep(0.2)
    s.rts = False
end = time.time() + seconds
while time.time() < end:
    try:
        sys.stdout.write(s.read(4096).decode(errors="replace"))
        sys.stdout.flush()
    except serial.SerialException:  # USB drops out while the chip restarts
        time.sleep(0.3)
        try:
            s = serial.Serial(port, 115200, timeout=0.2)
        except serial.SerialException:
            pass
