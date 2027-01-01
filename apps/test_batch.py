"""Prove concurrent requests reach the server before any response is released."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
from pathlib import Path
import subprocess as sp
from threading import Barrier, Thread
import time

ROOT = Path(__file__).resolve().parents[1]
SUFFIX = ".exe" if os.name == "nt" else ""
APP = ROOT / "build" / ("batch" + SUFFIX)
CHECK = ROOT / "build" / ("batch-check" + SUFFIX)
ENV = {**os.environ, "NO_PROXY": "*", "no_proxy": "*"}


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        path = self.path[1:]
        if path.startswith("together"):
            self.server.gate.wait(timeout=5)
            if path.endswith("0"):
                time.sleep(.05)
        if path.startswith("delay"):
            time.sleep(.075)
        code = {"missing": 404, "moved": 302}.get(path, 200)
        body = {"full": bytes(range(256)) * 128, "overflow": b"x" * 32769}.get(path, path.encode())
        self.send_response(code)
        if code == 302:
            self.send_header("Location", "/ok")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


def run(args, expected=None, app=APP):
    p = sp.run([app, *args], env=ENV, capture_output=True, timeout=16)
    if expected is None:
        assert p.returncode == 4 and b"R111" in p.stderr and not p.stdout, p
    else:
        assert p.returncode == 0 and p.stdout == expected and not p.stderr, p


if __name__ == "__main__":
    with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        server.gate = Barrier(4)
        thread = Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            url = f"http://127.0.0.1:{server.server_port}/"
            run([url + f"together{i}" for i in range(4)], b"together0together1together2together3")
            run([url + "ok"], b"", CHECK)
            run(["--serial", url + "ok", url + "full", url], b"ok" + bytes(range(256)) * 128)
            run([url + "ok"] * 8, b"ok" * 8)
            for path in ("missing", "moved", "overflow"):
                run([url + "ok", url + path])
            run([url + "ok", Path(__file__).resolve().as_uri()])
            run([url.replace("127.", "user@127.")])
            run([url] * 9)
            run([])
            run(["--serial"])
        finally:
            server.shutdown()
            thread.join()
    print("Batch overlap, order, cancellation, reuse, limits and failure cases passed")
