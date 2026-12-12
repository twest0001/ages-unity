#!/usr/bin/env python3
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
"""A small receiver for AGES playtest reports (standard library only).

    AGES_PLAYTEST_TOKEN=<secret> python3 playtest_receiver.py --port 8787 --store ./playtest-data

The game posts multipart form data to <address>/report with the header "Authorization: Bearer <token>": a field named
"report" (report.json) and any number of files. Each report is stored in <store>/<build id>/<time>_<kind>_<random>/.
Session summaries are also copied to <store>/telemetry/ so the Playtest window can summarize that folder.
Put it behind HTTPS (a reverse proxy or a tunnel) before giving testers the address. Nothing here sends anything onward.
"""
import argparse
import hmac
import json
import os
import re
import secrets
import sys
import threading
import time
from collections import defaultdict, deque
from datetime import datetime, timezone
from email import policy
from email.parser import BytesParser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

MAX_FILES = 12
SAFE = re.compile(r"[^A-Za-z0-9._-]")


def safe_name(name, fallback="file"):
    name = os.path.basename((name or "").replace("\\", "/"))
    name = SAFE.sub("_", name).lstrip(".")[:80]
    return name or fallback


class State:
    def __init__(self, store, token, max_bytes, per_minute):
        self.store = store
        self.token = token
        self.max_bytes = max_bytes
        self.per_minute = per_minute
        self.hits = defaultdict(deque)
        self.lock = threading.Lock()

    def allowed(self, ip):
        now = time.time()
        with self.lock:
            q = self.hits[ip]
            while q and now - q[0] > 60:
                q.popleft()
            if len(q) >= self.per_minute:
                return False
            q.append(now)
            return True


def make_handler(state):
    class Handler(BaseHTTPRequestHandler):
        server_version = "AgesPlaytestReceiver/1"

        def log_message(self, fmt, *args):  # no tokens or bodies in the log
            sys.stderr.write("%s %s\n" % (self.address_string(), fmt % args))

        def _send(self, code, obj):
            body = json.dumps(obj).encode()
            self.send_response(code)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            if self.path == "/health":
                self._send(200, {"ok": True})
            else:
                self._send(404, {"ok": False, "error": "not found"})

        def do_POST(self):
            if self.path.rstrip("/") != "/report":
                return self._send(404, {"ok": False, "error": "not found"})
            if state.token:
                got = self.headers.get("Authorization", "")
                want = "Bearer " + state.token
                if not hmac.compare_digest(got.encode(), want.encode()):
                    return self._send(401, {"ok": False, "error": "bad token"})
            if not state.allowed(self.client_address[0]):
                return self._send(429, {"ok": False, "error": "too many reports, try again in a minute"})
            try:
                length = int(self.headers.get("Content-Length", "0"))
            except ValueError:
                return self._send(400, {"ok": False, "error": "bad length"})
            if length <= 0 or length > state.max_bytes:
                return self._send(413, {"ok": False, "error": "body too large (limit %d bytes)" % state.max_bytes})
            ctype = self.headers.get("Content-Type", "")
            if not ctype.lower().startswith("multipart/form-data"):
                return self._send(400, {"ok": False, "error": "multipart/form-data expected"})
            raw = self.rfile.read(length)
            msg = BytesParser(policy=policy.default).parsebytes(b"Content-Type: " + ctype.encode() + b"\r\nMIME-Version: 1.0\r\n\r\n" + raw)
            report, files = None, []
            for part in msg.iter_parts():
                name = part.get_param("name", header="content-disposition")
                filename = part.get_filename()
                payload = part.get_payload(decode=True) or b""
                if name == "report" and not filename:
                    report = payload
                elif filename and len(files) < MAX_FILES:
                    files.append((safe_name(filename), payload))
            if report is None:
                return self._send(400, {"ok": False, "error": "missing report field"})
            try:
                meta = json.loads(report.decode("utf-8"))
            except ValueError:
                return self._send(400, {"ok": False, "error": "report is not JSON"})
            build = safe_name(str(meta.get("buildId", "unknown")), "unknown")
            kind = safe_name(str(meta.get("kind", "report")), "report")
            stamp = datetime.now(timezone.utc).strftime("%Y%m%d-%H%M%S")
            rid = "%s_%s_%s" % (stamp, kind, secrets.token_hex(3))
            folder = os.path.join(state.store, build, rid)
            os.makedirs(folder, exist_ok=True)
            with open(os.path.join(folder, "report.json"), "wb") as f:
                f.write(report)
            for name, payload in files:
                if name == "report.json":
                    continue
                with open(os.path.join(folder, name), "wb") as f:
                    f.write(payload)
                if name == "telemetry.json":
                    tdir = os.path.join(state.store, "telemetry")
                    os.makedirs(tdir, exist_ok=True)
                    with open(os.path.join(tdir, "%s_%s.json" % (build, rid)), "wb") as f:
                        f.write(payload)
            self._send(200, {"ok": True, "id": rid, "files": [n for n, _ in files]})

    return Handler


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", default="127.0.0.1", help="address to listen on (default 127.0.0.1; use 0.0.0.0 behind a proxy)")
    ap.add_argument("--port", type=int, default=8787)
    ap.add_argument("--store", default="./playtest-data")
    ap.add_argument("--max-mib", type=float, default=64.0, help="largest accepted request")
    ap.add_argument("--per-minute", type=int, default=30, help="reports per minute per address")
    ap.add_argument("--no-auth", action="store_true", help="accept any request (local testing only)")
    args = ap.parse_args(argv)
    token = os.environ.get("AGES_PLAYTEST_TOKEN", "")
    if not token and not args.no_auth:
        ap.error("set AGES_PLAYTEST_TOKEN (or pass --no-auth for local testing)")
    os.makedirs(args.store, exist_ok=True)
    state = State(args.store, "" if args.no_auth else token, int(args.max_mib * 1024 * 1024), args.per_minute)
    httpd = ThreadingHTTPServer((args.host, args.port), make_handler(state))
    print("receiver on http://%s:%d, storing in %s" % (args.host, httpd.server_address[1], os.path.abspath(args.store)), file=sys.stderr)
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
