#!/usr/bin/env python3
"""Tiny 302 server for tools/nus_probe/net_test.sh.

NUSspli lets curl follow redirects (CURLOPT_FOLLOWLOCATION); the plugin's own transport has to
do the same for a mirror host that answers 3xx. This server redirects /ccs/download/... to the
real NUS CDN and /loop to itself, so net_test can exercise both the follow and the give-up path
without needing a redirecting CDN.

    python3 tools/nus_probe/redirect_server.py 18080
"""
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

CDN = "ccs.cdn.wup.shop.nintendo.net"


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"

    def do_GET(self):
        if self.path == "/loop":
            self.send_response(302)
            self.send_header("Location", "/loop")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if self.path.startswith("/ccs/download/"):
            self.send_response(302)
            self.send_header("Location", "http://" + CDN + self.path)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        self.send_response(404)
        self.send_header("Content-Length", "0")
        self.end_headers()

    def log_message(self, *args):
        pass


def main():
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 18080
    ThreadingHTTPServer(("127.0.0.1", port), Handler).serve_forever()


if __name__ == "__main__":
    main()
