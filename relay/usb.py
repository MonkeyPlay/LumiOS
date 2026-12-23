"""Connect Pip to the relay over the USB cable. Start it with tools/chat.sh.

Pip only goes online while this runs: it needs to hear HELLO every few seconds."""
import argparse
import queue
import re
import threading
import time

import serial

from relay import add_service_options, make_relay, respond

HELLO = b"@HI\n"
MARK = "@LUMI "


def main():
    p = argparse.ArgumentParser()
    p.add_argument("port")
    add_service_options(p)
    p.add_argument("--say", action="append", default=[], help="developer builds: act as if Pip heard this")
    a = p.parse_args()
    relay = make_relay(a)
    print("Press Ctrl+C to take Pip offline.", flush=True)

    out = queue.Queue()

    def work(line):
        reply, note = respond(relay, line, a.show)
        out.put(reply + b"\n")
        print(note, flush=True)

    says, end = list(a.say), time.monotonic() + a.seconds if a.seconds else None
    port, buffer, hello, next_say = None, b"", 0, None
    while end is None or time.monotonic() < end:
        try:
            if port is None:
                port = serial.Serial(a.port, 115200, timeout=0.05, write_timeout=1)
                buffer = b""
                next_say = time.monotonic() + 3
            if time.monotonic() >= hello:
                port.write(HELLO)
                hello = time.monotonic() + 2
            while not out.empty():
                port.write(b"@" + out.get())
            if says and time.monotonic() >= next_say:
                port.write(b"@SAY " + says.pop(0).encode() + b"\n")
                next_say = time.monotonic() + 14
            buffer += port.read(4096)
            *lines, buffer = buffer.split(b"\n")
            buffer = buffer[-8192:]
            for raw in lines:
                line = raw.decode(errors="replace").strip()
                if MARK in line:
                    threading.Thread(target=work, args=(line.split(MARK, 1)[1],), daemon=True).start()
                elif re.search(r"release to speech|chat: |^E \(|panic|rst:0x", line):
                    print("  pip:", line[:160], flush=True)
        except (serial.SerialException, OSError):
            if port is None:
                print("Waiting for Pip on", a.port, flush=True)
            port = None
            time.sleep(1)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        print("\nPip is offline again.")
