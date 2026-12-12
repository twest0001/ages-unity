#!/usr/bin/env python3
# Copyright (c) Tanner West. SPDX-License-Identifier: MIT
"""Tests the receiver: python3 test_receiver.py"""
import json
import os
import sys
import tempfile
import threading
import unittest
import urllib.error
import urllib.request
from http.server import ThreadingHTTPServer

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import playtest_receiver as rx  # noqa: E402


def multipart(fields, files):
    boundary = "----agesTest123"
    out = b""
    for k, v in fields.items():
        out += ("--%s\r\nContent-Disposition: form-data; name=\"%s\"\r\nContent-Type: application/json\r\n\r\n" % (boundary, k)).encode() + v.encode() + b"\r\n"
    for name, data in files:
        out += ("--%s\r\nContent-Disposition: form-data; name=\"files\"; filename=\"%s\"\r\nContent-Type: application/octet-stream\r\n\r\n" % (boundary, name)).encode() + data + b"\r\n"
    out += ("--%s--\r\n" % boundary).encode()
    return out, "multipart/form-data; boundary=" + boundary


class ReceiverTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.state = rx.State(self.dir.name, "s3cret", 1024 * 1024, 100)
        self.httpd = ThreadingHTTPServer(("127.0.0.1", 0), rx.make_handler(self.state))
        self.url = "http://127.0.0.1:%d" % self.httpd.server_address[1]
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()

    def tearDown(self):
        self.httpd.shutdown()
        self.httpd.server_close()
        self.dir.cleanup()

    def post(self, body, ctype, token="s3cret"):
        req = urllib.request.Request(self.url + "/report", data=body, method="POST")
        req.add_header("Content-Type", ctype)
        if token:
            req.add_header("Authorization", "Bearer " + token)
        try:
            with urllib.request.urlopen(req) as r:
                return r.status, json.loads(r.read())
        except urllib.error.HTTPError as e:
            return e.code, json.loads(e.read())

    def test_stores_report_and_files(self):
        body, ctype = multipart({"report": json.dumps({"buildId": "20261212-1530-abc1234", "kind": "bug"})}, [("screenshot.png", b"PNGDATA"), ("../../evil.txt", b"x")])
        code, obj = self.post(body, ctype)
        self.assertEqual(200, code, obj)
        folder = os.path.join(self.dir.name, "20261212-1530-abc1234", obj["id"])
        self.assertTrue(os.path.exists(os.path.join(folder, "report.json")))
        self.assertEqual(b"PNGDATA", open(os.path.join(folder, "screenshot.png"), "rb").read())
        self.assertTrue(os.path.exists(os.path.join(folder, "evil.txt")), "path parts are removed from file names")
        self.assertFalse(os.path.exists(os.path.join(self.dir.name, "evil.txt")))

    def test_telemetry_is_copied(self):
        body, ctype = multipart({"report": json.dumps({"buildId": "b1", "kind": "session"})}, [("telemetry.json", b"{\"schema\":1}")])
        code, _ = self.post(body, ctype)
        self.assertEqual(200, code)
        self.assertEqual(1, len(os.listdir(os.path.join(self.dir.name, "telemetry"))))

    def test_bad_token_and_too_large(self):
        body, ctype = multipart({"report": "{}"}, [])
        self.assertEqual(401, self.post(body, ctype, token="wrong")[0])
        self.assertEqual(401, self.post(body, ctype, token=None)[0])
        big, ctype = multipart({"report": "{}"}, [("a.bin", b"x" * (2 * 1024 * 1024))])
        self.assertEqual(413, self.post(big, ctype)[0])

    def test_rejects_non_json_and_missing_report(self):
        body, ctype = multipart({"report": "not json"}, [])
        self.assertEqual(400, self.post(body, ctype)[0])
        body, ctype = multipart({"other": "{}"}, [])
        self.assertEqual(400, self.post(body, ctype)[0])

    def test_rate_limit(self):
        self.state.per_minute = 2
        body, ctype = multipart({"report": json.dumps({"buildId": "b"})}, [])
        codes = [self.post(body, ctype)[0] for _ in range(4)]
        self.assertEqual([200, 200, 429, 429], codes)


if __name__ == "__main__":
    unittest.main()
