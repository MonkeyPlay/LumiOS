"""Connect Pip to the relay over the home network. Start it with tools/chat.sh wifi.

This calls out on the network every two seconds. Pip answers the call with an encrypted
connection, checks our certificate and sends its token. tools/wifi.sh gave it both."""
import argparse
import hmac
import pathlib
import re
import socket
import ssl
import subprocess
import sys
import threading
import time

from relay import MAX_REQUEST, add_service_options, make_relay, respond

PRIVATE = pathlib.Path(__file__).parent / "private"
CALL_PORT, PORT = 4750, 4751
HELLO_S = 2
MARK = b"@LUMI "


def home_address():
    """This computer's address in the home network. Sends nothing."""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.connect(("192.0.2.1", 9))
        return s.getsockname()[0]


def everyone(address):
    """The address that reaches every device in the same network. macOS refuses the general one."""
    found = subprocess.run(["ifconfig"], capture_output=True, text=True).stdout
    match = re.search(rf"inet {re.escape(address)} .*?broadcast (\S+)", found)
    return match.group(1) if match else "255.255.255.255"


def call(port, stop):
    told = None
    while not stop.wait(HELLO_S):
        try:
            address = home_address()  # again each time: it changes with the network
            with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
                s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
                s.bind((address, 0))
                s.sendto(b"LUMI1 %d" % port, (everyone(address), CALL_PORT))
            told = None
        except OSError as e:
            if told != str(e):
                told = str(e)
                print("No network:", told, flush=True)


class Server:
    def __init__(self, relay, token, cert, key, show=False, port=PORT, host=""):
        self.relay, self.token, self.show = relay, token.encode(), show
        self.tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        self.tls.load_cert_chain(cert, key)
        self.guests = threading.Semaphore(4)
        self.socket = socket.create_server((host, port))
        self.port = self.socket.getsockname()[1]

    def run(self):
        while True:
            try:
                guest, _ = self.socket.accept()
            except OSError:
                return  # closed
            if self.guests.acquire(blocking=False):
                threading.Thread(target=self.serve, args=(guest,), daemon=True).start()
            else:
                guest.close()

    def serve(self, guest):
        known = False
        try:
            guest.settimeout(8)
            with self.tls.wrap_socket(guest, server_side=True) as pip:
                known = hmac.compare_digest(self.first_line(pip), self.token)
                if not known:
                    print("Refused a device with a wrong token.", flush=True)
                    time.sleep(1)
                    return
                print("Pip is connected.", flush=True)
                self.talk(pip)
        except (OSError, ValueError):  # includes ssl.SSLError and timeouts
            pass
        finally:
            guest.close()
            self.guests.release()
            if known:
                print("Pip is disconnected.", flush=True)

    @staticmethod
    def first_line(pip):
        line = b""
        while not line.endswith(b"\n"):
            byte = pip.recv(1)
            if not byte or len(line) > 100:
                raise ValueError("no token")
            line += byte
        return line.strip()

    def talk(self, pip):
        """One thread only, because a TLS connection must not be used by two: while an answer
        is being made elsewhere, this one goes on saying hello."""
        pip.settimeout(0.02)
        buffer, hello, answers = b"", 0, []
        while True:
            if time.monotonic() >= hello:
                pip.settimeout(5)
                pip.sendall(b"@HI\n")
                hello = time.monotonic() + HELLO_S
            while answers and answers[0]:
                pip.settimeout(5)
                pip.sendall(b"@" + answers.pop(0)[0] + b"\n")
            pip.settimeout(0.02)
            try:
                part = pip.recv(4096)
            except (TimeoutError, ssl.SSLWantReadError):
                continue
            if not part:
                return
            *lines, buffer = (buffer + part).split(b"\n")
            if len(buffer) > MAX_REQUEST + len(MARK):
                raise ValueError("line too long")
            for line in lines:
                if len(answers) < 3:
                    box = []
                    answers.append(box)
                    threading.Thread(target=self.work, args=(line.decode(errors="replace"), box), daemon=True).start()

    def work(self, line, box):
        reply, note = respond(self.relay, line, self.show)
        box.append(reply)
        print(note, flush=True)


def main():
    p = argparse.ArgumentParser()
    add_service_options(p)
    a = p.parse_args()
    files = [PRIVATE / n for n in ("token", "cert.pem", "key.pem")]
    if not all(f.exists() for f in files):
        sys.exit("Pip is not set up for Wi-Fi yet. Run tools/wifi.sh PORT once, with Pip on the USB cable.")
    server = Server(make_relay(a), files[0].read_text().strip(), files[1], files[2], a.show)
    stop = threading.Event()
    threading.Thread(target=server.run, daemon=True).start()
    threading.Thread(target=call, args=(server.port, stop), daemon=True).start()
    print("Calling Pip on the home network. Press Ctrl+C to take Pip offline.", flush=True)
    stop.wait(a.seconds or None)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        print("\nPip is offline again.")
