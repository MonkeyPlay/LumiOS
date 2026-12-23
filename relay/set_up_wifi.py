"""Give Pip the Wi-Fi settings over the USB cable. Start it with tools/wifi.sh.

Prints neither the password nor the token."""
import json
import os
import pathlib
import re
import secrets
import subprocess
import sys
import time

import serial

ROOT = pathlib.Path(__file__).parent.parent
PRIVATE = ROOT / "relay" / "private"


def identity():
    """Our certificate and Pip's token, made once."""
    os.umask(0o077)
    PRIVATE.mkdir(exist_ok=True)
    cert, key, token = PRIVATE / "cert.pem", PRIVATE / "key.pem", PRIVATE / "token"
    if not (cert.exists() and key.exists()):
        subprocess.run(["openssl", "ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", key], check=True)
        subprocess.run(["openssl", "req", "-new", "-x509", "-sha256", "-key", key, "-days", "7300",
                        "-subj", "/CN=lumios-relay", "-out", cert], check=True)
    if not token.exists():
        token.write_text(secrets.token_hex(32) + "\n")
    return cert.read_text(), token.read_text().strip()


def settings():
    values = {}
    for line in (ROOT / "wifi.env").read_text().splitlines():
        name, equals, value = line.partition("=")
        if equals and not name.startswith("#"):
            value = value.strip()
            if len(value) > 1 and value[0] == value[-1] == '"':
                value = value[1:-1]  # keeps spaces at the ends, which some networks have
            values[name.strip()] = value
    name, password = values.get("WIFI_NAME", ""), values.get("WIFI_PASSWORD", "")
    if not 1 <= len(name.encode()) <= 32 or not 8 <= len(password.encode()) <= 63:
        sys.exit("wifi.env needs WIFI_NAME (up to 32 characters) and WIFI_PASSWORD (8 to 63 characters).")
    return name, password


def main():
    if len(sys.argv) not in (2, 3) or (len(sys.argv) == 3 and sys.argv[2] != "--forget"):
        sys.exit("Usage: tools/wifi.sh PORT [--forget]")
    forget = len(sys.argv) == 3
    message = {}
    if not forget:
        name, password = settings()
        cert, token = identity()
        message = {"name": name, "password": password, "token": token, "cert": cert}
    line = b"\n@WIFI " + json.dumps(message).encode() + b"\n"

    port = serial.Serial(sys.argv[1], 115200, timeout=0.1, write_timeout=5)
    port.dtr = False  # restart Pip, so that it is known to listen
    port.rts = True
    time.sleep(0.2)
    port.rts = False
    text, sent, end = "", False, time.monotonic() + 60
    while time.monotonic() < end:
        try:
            text += port.read(4096).decode(errors="replace")
        except (serial.SerialException, OSError):  # USB drops out while it restarts
            time.sleep(0.3)
            try:
                port = serial.Serial(sys.argv[1], 115200, timeout=0.1, write_timeout=5)
            except (serial.SerialException, OSError):
                pass
            continue
        if not sent and "is ready" in text:
            time.sleep(1)
            port.write(line)
            sent = True
            print("Settings sent. Pip restarts and tries them.", flush=True)
        if sent and "settings were not stored" in text:
            sys.exit("Pip could not store the settings.")
        if sent and forget and "Wi-Fi is not set up" in text.split("settings stored")[-1]:
            return print("Pip has forgotten the Wi-Fi settings.")
        if sent and "on the home network" in text.split("settings stored")[-1]:
            return print("Pip is on the home network. Now start: tools/chat.sh wifi")
    reasons = re.findall(r"no Wi-Fi \(reason (\d+)\)", text)
    if reasons:
        hint = {"201": "Pip cannot find that network. Check the name, and that it is a 2.4 GHz network.",
                "15": "The password seems wrong.", "202": "The password seems wrong.", "204": "The password seems wrong."}
        sys.exit(hint.get(reasons[-1], f"No connection (reason {reasons[-1]})."))
    sys.exit("Pip did not answer. Is a build with sdkconfig.wifi on the board?")


if __name__ == "__main__":
    main()
