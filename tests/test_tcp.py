"""Nonblocking sockets, using only local ephemeral TCP listeners."""
import os
from pathlib import Path
import socketserver
import subprocess as sp
import tempfile
import threading
import unittest

ROOT = Path(__file__).resolve().parents[1]
RUIN = ROOT / ("ruin.exe" if os.name == "nt" else "ruin")
FLAGS = ["--native", ROOT / "apps/native/tcp.c"]
if os.name == "nt":
    FLAGS.extend(["--link", "ws2_32"])


class Echo(socketserver.BaseRequestHandler):
    def handle(self):
        self.request.settimeout(8)
        data = bytearray()
        while len(data) < self.server.expected:
            chunk = self.request.recv(self.server.expected - len(data))
            if not chunk:
                return
            data.extend(chunk)
        self.server.gate.wait(timeout=8)
        self.request.sendall(data + self.server.tail)


class SocketTests(unittest.TestCase):
    def exercise(self, source, args, expected, count, size, tail):
        with socketserver.ThreadingTCPServer(("127.0.0.1", 0), Echo) as server:
            server.expected = size
            server.tail = tail
            server.gate = threading.Barrier(count)
            thread = threading.Thread(target=server.serve_forever, args=(.05,), daemon=True)
            thread.start()
            try:
                p = sp.run([RUIN, "run", source, *FLAGS, "--", "127.0.0.1",
                            str(server.server_address[1]), *args], timeout=30, capture_output=True)
                self.assertEqual(p.returncode, 0, p.stderr)
                self.assertEqual(p.stdout, expected)
            finally:
                server.shutdown()
                thread.join()

    def test_stream(self):
        tail = bytes(range(256))*130
        self.exercise(ROOT/"apps/stream/main.rj", ["hello"], b"hello"+tail, 1, 5, tail)

    def test_overlap(self):
        # The server cannot reply to either slot until both have sent data.
        with tempfile.TemporaryDirectory() as work:
            source = Path(work) / "overlap.rj"
            api = (ROOT / "apps/stream/tcp.rj").read_text()
            source.write_text(api+"""fn main(){
                let port=parse_u64(arg(1));bytes b[4];b[0]=42;
                assert(tcp_open());assert(!tcp_open());
                assert(!tcp_start(16,arg(0),port));
                assert(!tcp_start(0,"invalid",port));
                assert(!tcp_start(0,arg(0),65536));
                for i in 0..2{
                    assert(tcp_start(i,arg(0),port));assert(!tcp_start(i,arg(0),port));
                    assert(tcp_wait(i,true,5000)==1i64);
                    assert(tcp_wait(i,false,60001)==-1);
                    assert(tcp_write(i,b,4,1)==-1);
                    assert(tcp_write(i,b,18446744073709551615,2)==-1);
                    assert(tcp_write(i,b,0,1)==1i64);
                    if i==0{assert(tcp_wait(i,false,0)==0i64);assert(tcp_read(i,b)==0i64);}
                }
                for i in 0..2{
                    assert(tcp_wait(i,false,5000)==1i64);
                    assert(tcp_read(i,b)==1i64);assert(b[0]==42);
                    assert(tcp_wait(i,false,5000)==1i64);assert(tcp_read(i,b)==-2);
                    tcp_close(i);tcp_close(i);assert(tcp_wait(i,false,0)==-1);
                }
                tcp_shutdown();tcp_shutdown();assert(tcp_open());tcp_shutdown();
            }""")
            self.exercise(source, [], b"", 2, 1, b"")

    def test_invalid_address(self):
        p = sp.run([RUIN, "run", ROOT/"apps/stream/main.rj", *FLAGS, "--", "invalid", "123", "test"],
                   timeout=30, capture_output=True)
        self.assertEqual(p.returncode, 4)
        self.assertIn(b"R111", p.stderr)
