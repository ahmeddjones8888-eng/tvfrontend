#!/usr/bin/env python3
"""Small OpenAI-compatible subtitle translation relay for TVF.

Run behind a TLS reverse proxy. The provider API key stays on the NAS.
"""
import hmac
import json
import os
import threading
import urllib.error
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

HOST = os.environ.get("TVF_RELAY_HOST", "127.0.0.1")
PORT = int(os.environ.get("TVF_RELAY_PORT", "8765"))
ACCESS_TOKEN = os.environ.get("TVF_RELAY_TOKEN", "")
PROVIDER_URL = os.environ.get("TVF_AI_URL", "https://api.openai.com/v1/chat/completions")
PROVIDER_KEY = os.environ.get("TVF_AI_KEY", "")
MODEL = os.environ.get("TVF_AI_MODEL", "gpt-4o-mini")
MAX_BODY = 64 * 1024
MAX_TEXT = 12 * 1024
LOCK = threading.Lock()


def json_bytes(value):
    return json.dumps(value, ensure_ascii=False).encode("utf-8")


class Handler(BaseHTTPRequestHandler):
    server_version = "TVFSubtitleRelay/0.1"

    def log_message(self, fmt, *args):
        # Never log request bodies, authorization headers or provider credentials.
        print("%s - %s" % (self.client_address[0], fmt % args), flush=True)

    def reply(self, status, payload):
        data = json_bytes(payload)
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        if self.path != "/health":
            return self.reply(404, {"error": "not_found"})
        self.reply(200, {"status": "ok", "service": "tvf-subtitle-relay"})

    def do_POST(self):
        if self.path != "/v1/translate":
            return self.reply(404, {"error": "not_found"})
        supplied = self.headers.get("Authorization", "")
        expected = "Bearer " + ACCESS_TOKEN
        if not ACCESS_TOKEN or not hmac.compare_digest(supplied, expected):
            return self.reply(401, {"error": "unauthorized"})
        try:
            size = int(self.headers.get("Content-Length", "0"))
        except ValueError:
            return self.reply(400, {"error": "invalid_content_length"})
        if size <= 0 or size > MAX_BODY:
            return self.reply(413, {"error": "request_too_large"})
        try:
            req = json.loads(self.rfile.read(size).decode("utf-8"))
        except (UnicodeDecodeError, json.JSONDecodeError):
            return self.reply(400, {"error": "invalid_json"})
        text = req.get("text") if isinstance(req, dict) else None
        target = req.get("target") if isinstance(req, dict) else None
        if not isinstance(text, str) or not text.strip() or len(text) > MAX_TEXT:
            return self.reply(400, {"error": "invalid_text"})
        languages = {"fr": "French", "ar": "Arabic"}
        if target not in languages:
            return self.reply(400, {"error": "unsupported_target"})
        if not PROVIDER_KEY:
            return self.reply(503, {"error": "provider_not_configured"})

        prompt = (
            "Translate the subtitle text into " + languages[target] + ". "
            "Preserve line breaks, names, numbers and meaning. "
            "Return only the translated subtitle text. "
            "Do not add explanations or quotation marks."
        )
        payload = json_bytes({
            "model": MODEL,
            "temperature": 0,
            "messages": [
                {"role": "system", "content": prompt},
                {"role": "user", "content": text}
            ]
        })
        upstream = urllib.request.Request(
            PROVIDER_URL, data=payload,
            headers={
                "Authorization": "Bearer " + PROVIDER_KEY,
                "Content-Type": "application/json",
                "Accept": "application/json"
            },
            method="POST"
        )
        try:
            with urllib.request.urlopen(upstream, timeout=15) as response:
                answer = json.loads(response.read(256 * 1024).decode("utf-8"))
            translated = answer["choices"][0]["message"]["content"]
            if not isinstance(translated, str) or not translated.strip():
                raise ValueError("empty provider response")
            self.reply(200, {"text": translated.strip(), "target": target})
        except urllib.error.HTTPError as exc:
            # Do not forward provider response bodies; they may contain sensitive details.
            self.reply(502, {"error": "provider_http_error", "status": exc.code})
        except (urllib.error.URLError, TimeoutError):
            self.reply(504, {"error": "provider_timeout"})
        except (KeyError, IndexError, TypeError, ValueError, json.JSONDecodeError):
            self.reply(502, {"error": "invalid_provider_response"})


if __name__ == "__main__":
    if not ACCESS_TOKEN:
        raise SystemExit("TVF_RELAY_TOKEN must be set")
    ThreadingHTTPServer((HOST, PORT), Handler).serve_forever()
