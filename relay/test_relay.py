"""relay/.venv/bin/python relay/test_relay.py   (without the packages, the Claude tests are skipped)"""
import http.server
import json
import threading
import unittest

from relay import DeepSeek, Rejected, Relay, check_reply, check_request, mock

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


if __name__ == "__main__":
    unittest.main()
