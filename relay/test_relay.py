"""relay/.venv/bin/python relay/test_relay.py   (without the packages, the Claude tests are skipped)"""
import contextlib
import http.server
import io
import json
import os
import pathlib
import re
import socket
import ssl
import subprocess
import tempfile
import threading
import unittest

import wifi
from relay import PROMPTS, DeepSeek, Rejected, Relay, check_reply, check_request, mock

try:
    from claude import Claude
except ImportError:
    Claude = None


def ask(text="I made you a sticker.", **more):
    return json.dumps({"turn_id": "42", "character": "pip", "text": text, "history": [], **more})


class Requests(unittest.TestCase):
    def test_two_related_turns(self):
        relay = Relay(mock)
        first = relay.answer(ask())
        self.assertEqual(first, {"turn_id": "42", "text": "For me? What did you draw?", "mood": "curious"})
        second = relay.answer(ask("A strawberry", turn_id="43", history=[{"heard": "I made you a sticker.", "said": first["text"]}]))
        self.assertEqual((second["turn_id"], second["text"]), ("43", "Then I'll wear it on my tummy."))

    def test_bad_requests(self):
        turn = {"heard": "a", "said": "b"}
        for line in ("", "hello", "[]", "null", ask(""), ask("   "), ask("a" * 401), ask("x" * 7000), ask(5), ask(audio="UklGRg=="),
                     ask(turn_id="x"), ask(turn_id=42), ask(character="shark"), ask(history=[turn] * 4), ask(history=["a"]),
                     ask(history="a"), ask(history=[{"heard": "a"}])):
            with self.subTest(line=line[:60]), self.assertRaises(Rejected):
                check_request(line)

    def test_rate_limit(self):
        now = [0.0]
        relay = Relay(mock, lambda: now[0])
        for _ in range(12):
            relay.answer(ask())
        with self.assertRaises(Rejected):
            relay.answer(ask())
        now[0] = 61
        relay.answer(ask())


class Openings(unittest.TestCase):
    def test_same_in_prompt_and_firmware(self):
        header = (pathlib.Path(__file__).parent.parent / "main/openers.h").read_text()
        ready = re.findall(r'"([^"]+)"', header.split("#define OPENERS")[1])
        asked = re.search(r"Begin with one of these openings.*?: (.*?) Do not", PROMPTS["pip"])[1]
        self.assertEqual(ready, re.findall(r'"([^"]+)"', asked))


class Quiet(unittest.TestCase):
    def test_same_in_prompt_and_firmware(self):
        header = (pathlib.Path(__file__).parent.parent / "main/chat.h").read_text()
        self.assertIn(re.search(r'#define CHAT_QUIET ("[^"]+")', header)[1], PROMPTS["pip"])


class Replies(unittest.TestCase):
    def test_cleaned(self):
        self.assertEqual(check_reply('{"text":" I\u2019m  sleepy\u2026 \U0001F634","mood":"sleepy"}'), ("I'm sleepy...", "sleepy"))
        self.assertEqual(check_reply('{"text":"Hi!","mood":"evil"}'), ("Hi!", "calm"))
        text, _ = check_reply(json.dumps({"text": "One sentence. " + "word " * 80, "mood": "calm"}))
        self.assertEqual(text, "One sentence.")

    def test_rejected(self):
        for content in (None, "", "   ", "Hello!", "[]", "{}", '{"text":5}', '{"text":""}', '{"text":"\U0001F634"}',
                        '{"text":"see http://x.y"}', '{"text":"<pitch level=9>hi"}', json.dumps({"text": "word " * 80})):
            with self.subTest(content=content), self.assertRaises(Rejected):
                check_reply(content)


class Server(unittest.TestCase):
    """DeepSeek's side, played by a local server."""

    def setUp(self):
        test = self
        test.seen, test.status, test.answer = [], 200, None

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_POST(self):
                test.seen.append((dict(self.headers), json.loads(self.rfile.read(int(self.headers["Content-Length"])))))
                self.send_response(test.status)
                self.send_header("Content-Type", "application/json")
                self.end_headers()
                self.wfile.write(test.answer)

            def log_message(self, *a):
                pass

        self.server = http.server.HTTPServer(("127.0.0.1", 0), Handler)
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        self.relay = Relay(DeepSeek("test-key", url=f"http://127.0.0.1:{self.server.server_port}/"))

    def tearDown(self):
        self.server.shutdown()
        self.server.server_close()

    def reply(self, content, finish="stop"):
        self.answer = json.dumps({"choices": [{"finish_reason": finish, "message": {"content": content}}]}).encode()

    def test_only_text_is_sent(self):
        self.reply('{"text":"Yum!","mood":"happy"}')
        out = self.relay.answer(ask("A strawberry", history=[{"heard": "I made a sticker", "said": "What is it?"}]))
        self.assertEqual(out, {"turn_id": "42", "text": "Yum!", "mood": "happy"})
        headers, body = self.seen[0]
        self.assertEqual(headers["Authorization"], "Bearer test-key")
        self.assertEqual(set(body), {"model", "messages", "thinking", "response_format", "max_tokens"})
        self.assertEqual(body["thinking"], {"type": "disabled"})
        self.assertEqual([m["role"] for m in body["messages"]], ["system", "user", "assistant", "user"])
        self.assertTrue(all(isinstance(m["content"], str) for m in body["messages"]))

    def test_failures(self):
        for status in (400, 401, 402, 429, 500):
            self.status, self.answer = status, b"{}"
            with self.subTest(status=status), self.assertRaises(Rejected) as e:
                self.relay.answer(ask("secret words"))
            self.assertNotIn("secret", str(e.exception))
        self.status = 200
        for answer in (b"", b"{}", b'{"choices":[]}', b"<html>"):
            self.answer = answer
            with self.subTest(answer=answer), self.assertRaises(Rejected):
                self.relay.answer(ask())

    def test_cut_off(self):
        self.reply('{"text":"Hi', "length")
        with self.assertRaises(Rejected):
            self.relay.answer(ask())

    def test_unreachable(self):
        with self.assertRaises(Rejected):
            Relay(DeepSeek("k", url="http://127.0.0.1:9/")).answer(ask())


@unittest.skipUnless(Claude, "anthropic is not installed")
class ClaudeServer(Server):
    """The same tests with Claude's side played by the local server."""

    def setUp(self):
        super().setUp()
        self.relay = Relay(Claude("test-key", base_url=f"http://127.0.0.1:{self.server.server_port}"))

    def reply(self, content, finish="end_turn"):
        self.answer = json.dumps({
            "id": "msg_1", "type": "message", "role": "assistant", "model": "claude-opus-5-6", "stop_sequence": None,
            "stop_reason": {"stop": "end_turn", "length": "max_tokens"}.get(finish, finish),
            "content": [{"type": "thinking", "thinking": "", "signature": "x"}, {"type": "text", "text": content}],
            "usage": {"input_tokens": 1, "output_tokens": 1}}).encode()

    def test_only_text_is_sent(self):
        self.reply('{"text":"Yum!","mood":"happy"}')
        out = self.relay.answer(ask("A strawberry", history=[{"heard": "I made a sticker", "said": "What is it?"}]))
        self.assertEqual(out, {"turn_id": "42", "text": "Yum!", "mood": "happy"})
        body = self.seen[0][1]
        self.assertEqual(set(body), {"model", "max_tokens", "system", "messages", "output_config", "fallbacks"})
        self.assertEqual([m["role"] for m in body["messages"]], ["user", "assistant", "user"])
        self.assertTrue(all(isinstance(m["content"], str) for m in body["messages"]))

    def test_declined(self):
        for reason in ("refusal", "schema_enforcement_failed"):
            self.reply("", reason)
            with self.subTest(reason=reason), self.assertRaises(Rejected):
                self.relay.answer(ask())

    def test_unreachable(self):
        with self.assertRaises(Rejected):
            Relay(Claude("k", base_url="http://127.0.0.1:9")).answer(ask())



class WifiTest(unittest.TestCase):
    """The network entrance, over a real encrypted connection on this computer."""

    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory()
        cls.cert, cls.key = (os.path.join(cls.folder.name, n) for n in ("cert.pem", "key.pem"))
        subprocess.run(["openssl", "ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", cls.key], check=True)
        subprocess.run(["openssl", "req", "-new", "-x509", "-sha256", "-key", cls.key, "-days", "2",
                        "-subj", "/CN=test", "-out", cls.cert], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.folder.cleanup()

    def setUp(self):
        quiet = contextlib.redirect_stdout(io.StringIO())
        self.printed = quiet.__enter__()
        self.addCleanup(quiet.__exit__, None, None, None)
        self.server = wifi.Server(Relay(mock), "secret", self.cert, self.key, port=0, host="127.0.0.1")
        self.addCleanup(self.server.socket.close)
        threading.Thread(target=self.server.run, daemon=True).start()

    def connect(self, token, trust=None):
        context = ssl.create_default_context(cafile=trust or self.cert)
        context.check_hostname = False
        pip = context.wrap_socket(socket.create_connection(("127.0.0.1", self.server.port), timeout=5))
        self.addCleanup(pip.close)
        pip.sendall(token + b"\n")
        return pip, pip.makefile("rb")

    def test_conversation(self):
        pip, lines = self.connect(b"secret")
        self.assertEqual(lines.readline(), b"@HI\n")
        pip.sendall(json.dumps({"turn_id": "7", "character": "pip", "text": "hidden words", "history": []}).encode() + b"\n")
        line = lines.readline()
        while line == b"@HI\n":
            line = lines.readline()
        self.assertEqual(json.loads(line[1:])["turn_id"], "7")
        self.assertNotIn("hidden words", self.printed.getvalue())

    def test_wrong_token(self):
        for token in (b"wrong", b"", b"secret2"):
            _, lines = self.connect(token)
            self.assertEqual(lines.read(), b"")

    def test_unencrypted(self):
        with socket.create_connection(("127.0.0.1", self.server.port), timeout=5) as s:
            s.sendall(b"secret\n")
            try:
                self.assertNotIn(b"@HI", s.recv(100))
            except ConnectionError:
                pass

    def test_too_long(self):
        pip, lines = self.connect(b"secret")
        try:
            pip.sendall(b"x" * 20000)
            self.assertNotIn(b"turn_id", lines.read())
        except OSError:
            pass


if __name__ == "__main__":
    unittest.main()
