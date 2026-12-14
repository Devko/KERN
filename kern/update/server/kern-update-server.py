#!/usr/bin/env python3
"""The reference web service for KERN's online update (docs/concept/54-online-update.md §5).

It serves a folder of signed releases read-only, and nothing else:

    <root>/<channel>/manifest.json        what the newest release is
    <root>/<channel>/manifest.json.sig    KERN's Ed25519 signature over it
    <root>/<channel>/kern-<n>.tar         the release archives (older ones may stay)

    python3 kern-update-server.py ROOT [--port 8080] [--bind 127.0.0.1] [--cert C.pem --key K.pem]

There is nothing to keep secret on this server and nothing to trust it with: a card installs a release
only if the manifest's signature checks out against the public key on the card. A compromised or
misconfigured server can at worst withhold updates. The private release key never goes near it.

In production put it behind the web server that already terminates TLS for the site (nginx
snippet in README.md) or serve the folder as plain static files: this script is one way to do that,
not a requirement. Standard library only; no request is logged (no player's address is kept).
"""
import argparse
import http.server
import os
import re
import ssl
import sys

CHANNEL = re.compile(r"^[a-z0-9-]{1,32}$")
FILE = re.compile(r"^(manifest\.json|manifest\.json\.sig|kern-[0-9]{1,9}\.tar)$")


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    server_version = "kern-update-server"
    sys_version = ""

    def log_message(self, *args):   # privacy: nothing about who asked
        pass

    def _target(self):
        parts = self.path.split("?", 1)[0].strip("/").split("/")
        if len(parts) != 2 or not CHANNEL.match(parts[0]) or not FILE.match(parts[1]):
            return None
        path = os.path.join(self.server.root, parts[0], parts[1])
        return path if os.path.isfile(path) and not os.path.islink(path) else None

    def _send(self, head_only):
        path = self._target()
        if path is None:
            body = b"not found\n"
            self.send_response(404)
            self.send_header("Content-Type", "text/plain")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Connection", "close")
            self.end_headers()
            if not head_only:
                self.wfile.write(body)
            return
        size = os.path.getsize(path)
        self.send_response(200)
        self.send_header("Content-Type", "application/json" if path.endswith(".json") else "text/plain" if path.endswith(".sig") else "application/x-tar")
        self.send_header("Content-Length", str(size))
        # The manifest is the one thing that changes: never let a cache hold an old one. Archives never change.
        self.send_header("Cache-Control", "no-cache" if "manifest" in path else "public, max-age=31536000, immutable")
        self.send_header("Connection", "close")
        self.end_headers()
        if head_only:
            return
        with open(path, "rb") as f:
            while True:
                chunk = f.read(65536)
                if not chunk:
                    break
                self.wfile.write(chunk)

    def do_GET(self):
        self._send(False)

    def do_HEAD(self):
        self._send(True)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[1])
    ap.add_argument("root")
    ap.add_argument("--port", type=int, default=8080)
    ap.add_argument("--bind", default="127.0.0.1")
    ap.add_argument("--cert")
    ap.add_argument("--key")
    a = ap.parse_args()
    if not os.path.isdir(a.root):
        sys.exit("not a folder: " + a.root)
    srv = http.server.ThreadingHTTPServer((a.bind, a.port), Handler)
    srv.root = os.path.realpath(a.root)
    if a.cert and a.key:
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.load_cert_chain(a.cert, a.key)
        ctx.minimum_version = ssl.TLSVersion.TLSv1_2
        srv.socket = ctx.wrap_socket(srv.socket, server_side=True)
    print("serving %s on %s:%d" % (srv.root, a.bind, a.port), file=sys.stderr)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
