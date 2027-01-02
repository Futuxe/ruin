"""Exercise each Relay renderer under a private Linux Xvfb display."""
import json
import os
from pathlib import Path
import platform
import sqlite3
import statistics
import sys
import subprocess as sp
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]


def xdo(*args):
    return sp.check_output(["xdotool", *args], timeout=10, text=True).strip()


def cpu_ms(pid):
    fields = Path(f"/proc/{pid}/stat").read_text().split()
    return 1000 * (int(fields[13]) + int(fields[14])) / os.sysconf("SC_CLK_TCK")


def memory(pid):
    fields = Path(f"/proc/{pid}/status").read_text().splitlines()
    return int(next(line.split()[1] for line in fields if line.startswith("VmHWM:")))


def focused_window(process):
    start = time.monotonic()
    while True:
        result = sp.run(["xdotool", "search", "--onlyvisible", "--name", "^Relay"],
                        stdout=sp.PIPE, text=True, timeout=5)
        if result.stdout.strip():
            window = result.stdout.splitlines()[0]
            break
        if process.poll() is not None or time.monotonic() - start > 10:
            raise RuntimeError("no Relay window")
        time.sleep(.005)
    xdo("windowfocus", "--sync", window)

    def expect(channel, count):
        stop = time.monotonic() + 5
        while time.monotonic() < stop:
            title = xdo("getwindowname", window)
            if title.split() == ["Relay", "/", channel, "/", str(count)]:
                return
            time.sleep(.025)
        raise AssertionError((channel, count, title))

    return window, expect


def run(app, database, exercise):
    start = time.monotonic()
    process = sp.Popen([app, database])
    try:
        window, expect = focused_window(process)
        expect("General", 0 if exercise else 2)
        visible = 1000 * (time.monotonic() - start)
        if exercise:
            for i, body in enumerate(["first post", "quote's test"]):
                xdo("type", "--delay", "8", body)
                xdo("key", "Return")
                expect("General", i + 1)
            xdo("key", "ctrl+f")
            xdo("type", "FIRST")
            expect("General", 1)
            xdo("key", "Escape")
            expect("General", 2)
            xdo("key", "ctrl+2")
            expect("Ideas", 0)
            xdo("type", "test idea")
            xdo("key", "Return")
            expect("Ideas", 1)
            xdo("key", "ctrl+1")
            expect("General", 2)
            # Blank submit must not post a digit leaked from the shortcut.
            xdo("key", "Return")
        time.sleep(.3)
        cpu = cpu_ms(process.pid)
        t = time.monotonic()
        time.sleep(2)
        idle = cpu_ms(process.pid) - cpu
        elapsed = time.monotonic() - t
        peak = memory(process.pid)
        xdo("key", "ctrl+q")
        assert process.wait(timeout=5) == 0
        return dict(visible_ms=round(visible, 2), idle_ms=round(idle, 2),
                    idle_window_ms=round(elapsed * 1000, 2), peak_kib=peak)
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()


if __name__ == "__main__":
    app = ROOT / "build" / ("relay-gpu" if "--gpu" in sys.argv else "relay-light" if "--light" in sys.argv else "relay")
    with tempfile.TemporaryDirectory() as work:
        db = Path(work) / "messages.db"
        first = run(app, db, True)
        with sqlite3.connect(db) as con:
            assert con.execute("SELECT room,body FROM relay ORDER BY id").fetchall() == [
                (0, "first post"), (0, "quote's test"), (1, "test idea")]
        con.close()
        samples = [run(app, db, False) for _ in range(5)]
        model = next(s.split(": ", 1)[-1] for s in Path("/proc/cpuinfo").read_text().splitlines()
                     if s.startswith("model name"))
        print("RELAY", json.dumps(dict(cpu=model, platform=platform.platform(), binary_bytes=app.stat().st_size,
              name=app.name, sdl=sp.check_output(["pkg-config", "--modversion", "sdl2"], text=True).strip() if "--gpu" in sys.argv else None,
              xft=sp.check_output(["pkg-config", "--modversion", "xft"], text=True).strip(),
              gtk=sp.check_output(["pkg-config", "--modversion", "gtk+-3.0"], text=True).strip(),
              sqlite=sqlite3.sqlite_version, clock_ticks=os.sysconf("SC_CLK_TCK"), interaction=first,
              samples=samples, medians={k: statistics.median(s[k] for s in samples) for k in first})))
