#!/usr/bin/env python3
"""Reference payload backend for MinecraftLauncher (--backend mode).

Holds the client DLL server-side; the launcher never downloads it to disk.
On each request it returns a FRESH per-run XOR key + XOR-transformed body.

    GET /payload?nonce=<run-token>
    Header: X-Payload-Token: <run-token>

Response:
    body: XOR(client.dll, key, period)
    X-Xor-Key-Hex: <hex key>
    X-Xor-Period: <period>

HONEST NOTE: this XOR layer is transport/static packing, NOT encryption. Run
behind HTTPS (e.g. a reverse proxy / TLS on the VDS). The per-run token is a
nonce; pair it with TLS + real auth before anything sensitive. Once decoded,
payload bytes are in memory in clear form. Nothing here makes a cheat
undetectable.
"""

import os
import secrets
from http.server import BaseHTTPRequestHandler, HTTPServer

DLL_PATH = os.environ.get("MCUI_PAYLOAD", os.path.join(os.path.dirname(__file__), "client.dll"))
PERIOD = int(os.environ.get("MCUI_XOR_PERIOD", "3"))  # 2 or 3 supported
PORT = int(os.environ.get("MCUI_PORT", "8787"))
# Optional shared secret; empty disables. Per-run nonce is always echoed back.
REQUIRE_TOKEN = os.environ.get("MCUI_REQUIRE_TOKEN", "")


def xor_bytes(data: bytes, key: bytes, period: int) -> bytes:
    p = max(1, min(period, len(key)))
    out = bytearray(len(data))
    for i, b in enumerate(data):
        out[i] = b ^ key[i % p]
    return bytes(out)


class Handler(BaseHTTPRequestHandler):
    def _deny(self, code=403, msg=b"forbidden"):
        self.send_response(code)
        self.send_header("Content-Length", str(len(msg)))
        self.end_headers()
        self.wfile.write(msg)

    def do_GET(self):
        token = self.headers.get("X-Payload-Token", "")
        if REQUIRE_TOKEN and token != REQUIRE_TOKEN:
            return self._deny(401, b"bad token")
        if not token:
            return self._deny(400, b"missing per-run token")
        try:
            with open(DLL_PATH, "rb") as f:
                dll = f.read()
        except OSError:
            return self._deny(404, b"payload not found")

        key = secrets.token_bytes(16)               # fresh per-run XOR key
        period = PERIOD if PERIOD in (1, 2, 3) else 3
        body = xor_bytes(dll, key, period)

        self.send_response(200)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("X-Xor-Key-Hex", key.hex())
        self.send_header("X-Xor-Period", str(period))
        self.send_header("X-Payload-Token-Echo", token)
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


if __name__ == "__main__":
    print(f"serving {DLL_PATH} on 0.0.0.0:{PORT} period={PERIOD}")
    HTTPServer(("0.0.0.0", PORT), Handler).serve_forever()
