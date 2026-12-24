"""Answers from Claude, for relay.py. Needs relay/requirements.txt (tools/chat.sh installs it)."""
import json

import anthropic
import httpx2

from relay import MOODS, PROMPTS, TIMEOUT_S, Rejected

MODEL = "claude-sonnet-5-6"  # answers in about 0.9 s, Opus in 1.7 s
# Stay connected between questions; the usual 5 s would mean connecting again each time.
KEEP = httpx2.Limits(max_keepalive_connections=2, keepalive_expiry=180)
FORMAT = {"type": "json_schema", "schema": {
    "type": "object",
    "properties": {"text": {"type": "string"}, "mood": {"type": "string", "enum": list(MOODS)}},
    "required": ["text", "mood"],
    "additionalProperties": False}}


class Claude:
    def __init__(self, key, model=MODEL, **options):
        self.model = model
        # No retries: Pip stops waiting after 13 s.
        self.client = anthropic.Anthropic(api_key=key, timeout=TIMEOUT_S, max_retries=0,
                                          http_client=anthropic.DefaultHttpxClient(limits=KEEP), **options)

    def __call__(self, character, text, turns):
        messages = []
        for heard, said in turns:
            messages.append({"role": "user", "content": heard})
            messages.append({"role": "assistant", "content": json.dumps({"text": said, "mood": "calm"})})
        messages.append({"role": "user", "content": text})
        # Low effort for a quick answer; max_tokens leaves room for the thinking before it.
        request = dict(model=self.model, max_tokens=2000, system=PROMPTS[character], messages=messages,
                       output_config={"effort": "low", "format": FORMAT})
        try:
            if "haiku" in self.model:  # has no fallback model
                answer = self.client.messages.create(**request)
            else:  # another model answers if this one declines by mistake
                answer = self.client.beta.messages.create(
                    betas=["server-side-fallback-2026-07-01"], fallbacks="default", **request)
        except anthropic.AuthenticationError:
            raise Rejected("Claude refused the key") from None
        except anthropic.RateLimitError:
            raise Rejected("too many requests to Claude, or its spending limit is reached") from None
        except anthropic.APIStatusError as e:
            if "credit balance" in str(e):
                raise Rejected("the Claude Console account has no credit") from None
            raise Rejected(f"Claude error {e.status_code}") from None
        except anthropic.APIConnectionError as e:  # includes timeouts
            raise Rejected(f"could not reach Claude ({type(e).__name__})") from None
        except (anthropic.AnthropicError, ValueError):
            raise Rejected("Claude sent an unreadable answer") from None
        reason = getattr(answer, "stop_reason", None)
        if reason != "end_turn":
            raise Rejected(f"no usable answer ({reason})")
        return next((b.text for b in reversed(answer.content or []) if b.type == "text"), None)
