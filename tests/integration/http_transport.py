#!/usr/bin/env python3
"""Exercise curl's socket/timer integration against a local HTTP server."""

import http.server
import os
import subprocess
import sys
import threading
import time


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path == "/missing":
            self.send_error(404)
            return
        if self.path == "/slow":
            time.sleep(0.3)
        body = (bytes(range(251)) * 9000) if self.path == "/large" else b"hello media"
        try:
            self.send_response(200)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError):
            pass

    def log_message(self, *_args):
        pass


with http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    try:
        subprocess.run(
            [
                sys.argv[1],
                f"http://127.0.0.1:{server.server_port}/",
                f"http://localhost:{server.server_port}/",
            ],
            check=True,
            timeout=15,
            env={**os.environ, "http_proxy": "http://127.0.0.1:1", "no_proxy": ""},
        )
    finally:
        server.shutdown()
        thread.join()
