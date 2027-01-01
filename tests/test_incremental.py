"""Interactive builds must agree with fresh builds, including after failures."""
import json
import os
from pathlib import Path
import subprocess as sp
import tempfile
import threading
import unittest

ROOT = Path(__file__).resolve().parents[1]
SUFFIX = ".exe" if os.name == "nt" else ""
RUIN = ROOT / ("ruin" + SUFFIX)


class Incremental(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.root = Path(work.name)
        self.main = self.root / "main.rj"
        self.lib = self.root / "lib.rj"
        self.main.write_text('import "lib.rj"; fn main(){print(value()+1);}')
        self.lib.write_text('fn value()->u64{return 40;}')
        self.out = self.root / ("app" + SUFFIX)
        self.args = [RUIN, "build", self.main, "-o", self.out, "--speed", "--json"]

    def session(self):
        p = sp.Popen([*self.args, "--incremental", "--force"], text=True,
                     stdin=sp.PIPE, stdout=sp.PIPE, stderr=sp.PIPE)
        timer = threading.Timer(60, p.kill)
        timer.start()
        self.addCleanup(timer.cancel)
        self.addCleanup(p.__exit__, None, None, None)
        self.addCleanup(p.kill)
        self.p = p

    def request(self, status=0, command="build"):
        self.p.stdin.write(command + "\n")
        self.p.stdin.flush()
        row = json.loads(self.p.stdout.readline())
        self.assertEqual(row["status"], status)
        if status:
            self.assertFalse(row["backend"])
            return json.loads(self.p.stderr.readline())
        return row["parsed"], row["reused"], row["backend"]

    def verify(self, number):
        self.assertEqual(sp.check_output([self.out], text=True, timeout=10), f"{number}\n")
        normal = sp.check_output([RUIN, "run", self.main, "--speed"], text=True, timeout=20)
        self.assertEqual(normal, f"{number}\n")

    def finish(self, status=0):
        self.p.stdin.close()
        self.assertEqual(self.p.wait(timeout=10), status)
        self.assertFalse(list(self.root.glob("ruin-*")))

    def test_edit_restore_and_republish(self):
        self.session()
        self.assertEqual(self.request(), (2, 0, True))
        self.verify(41)
        self.out.write_bytes(b"edited")
        self.assertEqual(self.request(), (0, 2, False))
        self.verify(41)
        self.out.unlink()
        self.main.write_text(self.main.read_text() + " // comment")
        self.assertEqual(self.request(), (1, 1, False))
        self.verify(41)
        times = self.lib.stat()
        self.lib.write_text('fn value()->u64{return 41;}')
        os.utime(self.lib, ns=(times.st_atime_ns, times.st_mtime_ns))
        self.assertEqual(self.request(), (1, 1, True))
        self.verify(42)
        self.finish()

    def test_revalidate_dependencies_and_recover(self):
        self.session()
        self.request()
        good = self.out.read_bytes()
        original = self.lib.read_text()
        self.lib.unlink()
        self.assertEqual(self.request(1)["code"], "E211")
        self.lib.write_text('import "main.rj";' + original)
        self.assertEqual(self.request(1)["code"], "E213")
        self.lib.write_text('fn value(')
        self.assertTrue(self.request(1)["file"].endswith("lib.rj"))
        self.lib.write_text('fn value()->bool{return true;}')
        self.assertTrue(self.request(1)["file"].endswith("main.rj"))
        self.assertEqual(self.out.read_bytes(), good)
        self.lib.write_text(original)
        self.assertEqual(self.request(), (1, 1, False))
        self.verify(41)
        self.finish()

    def test_protocol_and_options(self):
        for args in ([], ["--emit-c", "--force"], ["--include", self.root, "--force"],
                     ["--link", "m", "--force"]):
            p = sp.run([*self.args, "--incremental", *args], input="", text=True,
                       capture_output=True, timeout=10)
            self.assertEqual(p.returncode, 2)
            self.assertEqual(json.loads(p.stderr)["code"], "E001")
        self.session()
        self.assertEqual(self.request(2, "wrong")["code"], "E001")
        self.assertEqual(self.request(2, "build" + " " * 4096)["code"], "E001")
        self.request()
        self.main.unlink()
        self.assertEqual(self.request(3)["code"], "E003")
        self.finish(3)
