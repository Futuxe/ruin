"""Measure four delayed loopback replies with one or four in flight."""
import argparse
import json
from pathlib import Path
import socketserver
import subprocess as sp
import tempfile
import threading
import time

from features import measure
from measure import ROOT, RUIN

CLIENT = """
fn main(){
    let port=parse_u64(arg(0));
    let width=parse_u64(arg(1));
    assert(width==1 || width==4);
    assert(tcp_open());
    bytes data[1];
    for batch in 0..(4/width){
        for i in 0..width{
            assert(tcp_start(i,"127.0.0.1",port));
            assert(tcp_wait(i,true,5000)==1i64);
            data[0]=batch*width+i;
            assert(tcp_write(i,data,0,1)==1i64);
        }
        for i in 0..width{
            assert(tcp_wait(i,false,5000)==1i64);
            assert(tcp_read(i,data)==1i64);
            write_from(data,1);
            tcp_close(i);
        }
    }
    tcp_shutdown();
}
"""


class Delay(socketserver.BaseRequestHandler):
    def handle(self):
        self.request.settimeout(5)
        value = self.request.recv(1)
        time.sleep(.040)
        self.request.sendall(value)


def benchmark(tmp):
    source, binary = tmp / "client.rj", tmp / "client"
    source.write_text((ROOT / "apps/stream/tcp.rj").read_text() + CLIENT)
    sp.run([RUIN, "build", source, "--speed", "--native", ROOT / "apps/native/tcp.c",
            "-o", binary], check=True)
    with socketserver.ThreadingTCPServer(("127.0.0.1", 0), Delay) as server:
        worker = threading.Thread(target=server.serve_forever, daemon=True)
        worker.start()
        try:
            cases = [(f"tcp/{n}", [binary, str(server.server_address[1]), str(n)], b"", bytes(range(4)))
                     for n in (1, 4)]
            return measure(tmp, cases)
        finally:
            server.shutdown()
            worker.join()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as work:
        result = benchmark(Path(work))
    print(result["medians"])
    with args.out.open("x", encoding="utf-8") as file:
        json.dump(result, file, indent=2)
        file.write("\n")
