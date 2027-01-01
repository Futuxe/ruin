"""Loopback HTTP test. Never contacts an external service."""
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
import os
import subprocess as sp
from threading import Thread

APP = Path(__file__).resolve().parents[1] / "build/fetch"
PAYLOAD = bytes(range(256)) * 128


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response({"/missing": 404, "/moved": 302}.get(self.path, 200))
        if self.path == "/moved":
            self.send_header("Location", "/")
        self.end_headers()
        if self.path != "/empty":
            self.wfile.write(PAYLOAD)
        if self.path == "/oversize":
            self.wfile.write(b"x")


def run(address, status, expected):
    result = sp.run([APP, address], capture_output=True, timeout=16,
                    env={**os.environ, "NO_PROXY": "*", "no_proxy": "*"})
    assert result.returncode == status, result.stderr
    if status:
        assert not result.stdout and expected in result.stderr and b"R111" in result.stderr
    else:
        assert result.stdout == expected


if __name__ == "__main__":
    with HTTPServer(("127.0.0.1", 0), Handler) as server:
        thread = Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            url = f"http://127.0.0.1:{server.server_port}"
            run(url, 0, PAYLOAD)
            run(url + "/empty", 0, b"")
            run(url + "/oversize", 4, b"32768-byte limit")
            run(url + "/missing", 4, b"HTTP request failed")
            run(url + "/moved", 4, b"Redirect blocked")
            run(Path(__file__).resolve().as_uri(), 4, b"Transfer failed")
        finally:
            server.shutdown()
            thread.join()
    print("All six HTTP cases passed")
