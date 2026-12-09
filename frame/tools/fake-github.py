#!/usr/bin/env python3
"""A stand-in for GitHub's releases API and its download host, for frame/test-app-update.sh (desktop only).

    fake-github.py ROOT PORTFILE

Listens on 127.0.0.1 (a free port, written to PORTFILE) and answers:
  GET /repos/simplysanatori/KartFrame/releases/latest   ROOT/latest.json (404 when there is none)
  GET /download/<anything>                              ROOT/files/<anything>
Like GitHub it refuses a request without a User-Agent (403). Switches, files in ROOT:
  ratelimit   the API answers 403 with x-ratelimit-remaining: 0, as GitHub does past 60 requests an hour
  cut         a download sends its full length but only half the bytes, then closes
  slow        a download comes in 64 KiB pieces, one every 0.2 s
Every request is appended to ROOT/requests.log ("<path> <user agent>").
"""
import http.server
import os
import sys
import time

ROOT = os.path.abspath(sys.argv[1])
API = "/repos/simplysanatori/KartFrame/releases/latest"


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def send(self, code, body=b"", headers=()):
        self.send_response(code)
        for k, v in headers:
            self.send_header(k, v)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        agent = self.headers.get("User-Agent", "")
        with open(os.path.join(ROOT, "requests.log"), "a") as log:
            log.write(f"{self.path} {agent}\n")
        if not agent:
            return self.send(403, b'{"message": "Request forbidden by administrative rules."}')
        if self.path == API:
            if os.path.exists(os.path.join(ROOT, "ratelimit")):
                return self.send(403, b'{"message": "API rate limit exceeded"}',
                                 [("x-ratelimit-remaining", "0"), ("x-ratelimit-reset", "1893456000")])
            path = os.path.join(ROOT, "latest.json")
            if not os.path.exists(path):
                return self.send(404, b'{"message": "Not Found"}')
            with open(path, "rb") as f:
                return self.send(200, f.read(), [("Content-Type", "application/json"), ("x-ratelimit-remaining", "59")])
        if self.path.startswith("/download/"):
            rel = os.path.normpath(self.path[len("/download/"):]).lstrip("/")
            path = os.path.join(ROOT, "files", rel)
            if ".." in rel.split("/") or not os.path.isfile(path):
                return self.send(404, b"Not Found")
            with open(path, "rb") as f:
                data = f.read()
            if os.path.exists(os.path.join(ROOT, "cut")):
                self.send_response(200)
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data[: len(data) // 2])
                self.wfile.flush()
                self.close_connection = True
                return
            if os.path.exists(os.path.join(ROOT, "slow")):
                self.send_response(200)
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                try:
                    for at in range(0, len(data), 65536):
                        self.wfile.write(data[at:at + 65536])
                        self.wfile.flush()
                        time.sleep(0.2)
                except (BrokenPipeError, ConnectionResetError):
                    pass  # the client stopped (Cancel)
                self.close_connection = True
                return
            return self.send(200, data, [("Content-Type", "application/octet-stream")])
        return self.send(404, b"Not Found")


server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
with open(sys.argv[2] + ".tmp", "w") as f:
    f.write(str(server.server_address[1]))
os.replace(sys.argv[2] + ".tmp", sys.argv[2])
server.serve_forever()
