"""Connect Pip to the relay over the USB cable. Start it with tools/chat.sh.

Pip only goes online while this runs: it needs to hear HELLO every few seconds."""
import argparse
import json
import os
import queue
import re
import sys
import threading
import time

import serial

from relay import DeepSeek, Rejected, Relay, mock

HELLO = b"@HI\n"
MARK = "@LUMI "


def main():
    p = argparse.ArgumentParser()
    p.add_argument("port")
    p.add_argument("--deepseek", action="store_true", help="send the words to DeepSeek; without it, answers are canned")
    p.add_argument("--show", action="store_true", help="show the conversation here (for adults testing; never saved)")
    p.add_argument("--say", action="append", default=[], help="developer builds: act as if Pip heard this")
    p.add_argument("--seconds", type=float, default=0, help="stop after this long")
    a = p.parse_args()
    if a.deepseek:
        key = os.environ.pop("DEEPSEEK_API_KEY", "")
        if not key:
            sys.exit("No DeepSeek key found. tools/chat.sh explains how to store it.")
        relay = Relay(DeepSeek(key, os.environ.get("DEEPSEEK_MODEL") or "deepseek-flash"))
        print("Pip is online. What Pip hears is sent as text to DeepSeek; sound never leaves the toy.")
    else:
        relay = Relay(mock)
        print("Practice mode: canned answers, nothing leaves this Mac.")
    print("Press Ctrl+C to take Pip offline.", flush=True)

    out = queue.Queue()

    def work(line):
        start = time.monotonic()
        try:
            reply = relay.answer(line)
            note = f"answered in {(time.monotonic() - start) * 1000:.0f} ms, {reply['mood']}"
            if a.show:
                note += f"\n  heard: {json.loads(line)['text']}\n  said:  {reply['text']}"
        except Rejected as e:
            try:
                turn_id = str(json.loads(line)["turn_id"])[:10]
            except (ValueError, KeyError, TypeError):
                turn_id = "0"
            reply, note = {"turn_id": turn_id, "error": 1}, f"no answer: {e}"
        out.put(json.dumps(reply).encode() + b"\n")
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
