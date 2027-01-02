"""Measure and check Relay on a private 24-bit Xvfb display. Run as a module."""
import argparse
from contextlib import closing
import ctypes
import hashlib
import json
import os
from pathlib import Path
import platform
import sqlite3
import statistics
import struct
import subprocess as sp
import tempfile
import time

from apps.test_relay import ROOT, focused_window, memory, xdo

DRAFT = "the quick brown fox jumps over the lazy dog " * 2
# The last scalar in the preview straddles the 256-byte boundary.
MESSAGES = [f"{i:02} " + "café example " * 18 + "界" + " large message " * 119 for i in range(79)]


def process_clock(pid):
    clock = ctypes.c_int()
    error = ctypes.CDLL(None).clock_getcpuclockid(pid, ctypes.byref(clock))
    if error:
        raise OSError(error, "clock_getcpuclockid")
    return lambda: time.clock_gettime_ns(clock.value)


def settle(cpu):
    # Title changes can precede a paint. Give the client time to drain its queue.
    deadline = time.monotonic() + 5
    while time.monotonic() < deadline:
        start = cpu()
        time.sleep(.08)
        if cpu() - start < 1_000_000:
            return
    raise TimeoutError("Relay did not settle")


def usage(pid, prefix):
    lines = Path(f"/proc/{pid}/smaps_rollup").read_text().splitlines()[1:]
    kb = {line.split(":")[0]: int(line.split()[1]) for line in lines}
    return {f"{prefix}_rss_kib": kb["Rss"],
            f"{prefix}_private_kib": kb["Private_Clean"] + kb["Private_Dirty"]}


def frame(window):
    dump = sp.check_output(["xwd", "-silent", "-id", window], timeout=5)
    header = struct.unpack_from(">25I", dump)
    assert header[1:4] == (7, 2, 24) and header[11] == 32
    # Ignore window metadata, color table and unused high byte of each pixel.
    data = dump[-header[12] * header[5]:]
    return hashlib.sha256(data[0::4] + data[1::4] + data[2::4]).hexdigest()


def run(app, db, check, messages=MESSAGES):
    with closing(sqlite3.connect(db)) as con, con:
        con.execute("CREATE TABLE relay(id INTEGER PRIMARY KEY, room INTEGER NOT NULL, body TEXT NOT NULL)")
        con.executemany("INSERT INTO relay(room,body) VALUES(0,?)", [(m,) for m in messages])
    frames = {}
    start = time.monotonic()
    p = sp.Popen([app, db])
    try:
        window, expect = focused_window(p)
        expect("General", len(messages))
        results = dict(visible_ms=round((time.monotonic() - start) * 1000, 3))
        cpu = process_clock(p.pid)
        xdo("mousemove", "--window", window, "430", "285")
        settle(cpu)
        results.update(usage(p.pid, "loaded"))
        before = cpu()
        time.sleep(1)
        results["idle_ms"] = round((cpu() - before) / 1e6, 3)
        if check:
            frames["loaded"] = frame(window)
        before = cpu()
        xdo("type", "--delay", "12", DRAFT)
        settle(cpu)
        results["type_ms"] = round((cpu() - before) / 1e6, 3)
        if check:
            frames["draft"] = frame(window)
        before = cpu()
        xdo("click", "--repeat", "18", "--delay", "8", "5")
        settle(cpu)
        results["scroll_ms"] = round((cpu() - before) / 1e6, 3)
        if check:
            frames["scroll"] = frame(window)
            for w, h in [("1080", "750"), ("720", "460")]:
                xdo("windowsize", "--sync", window, w, h)
                settle(cpu)
                frames[w] = frame(window)
        # Use the same channel clicks on both builds. Old SDL could insert a
        # shortcut digit into the draft, which has a separate regression test.
        xdo("mousemove", "--window", window, "68", "174", "click", "1")
        expect("Ideas", 0)
        settle(cpu)
        results.update(usage(p.pid, "empty"))
        if check:
            frames["empty"] = frame(window)
        xdo("mousemove", "--window", window, "68", "126", "click", "1")
        expect("General", len(messages))
        settle(cpu)
        xdo("key", "Return")
        expect("General", len(messages) + 1)
        settle(cpu)
        if check:
            frames["posted"] = frame(window)
            assert len(set(frames.values())) == len(frames), frames
        results["peak_kib"] = memory(p.pid)
        xdo("key", "ctrl+q")
        assert p.wait(timeout=5) == 0
    finally:
        if p.poll() is None:
            p.kill()
            p.wait()
    with closing(sqlite3.connect(db)) as con:
        rows = con.execute("SELECT room,body FROM relay ORDER BY id").fetchall()
        assert rows[:-1] == [(0, body) for body in messages], (app, db, len(rows))
        assert rows[-1] == (0, DRAFT), (app, db, rows[-1], DRAFT)
    return results, frames


def compare(name, builds, repeats):
    samples = {key: [] for key in builds}
    frames_by_build = {}
    with tempfile.TemporaryDirectory() as work:
        # X11 draws the channel name without the count. The same newest 12
        # messages fill every viewport in this test. Use this shorter reference
        # to avoid offscreen coordinates wrapping at 65536 in the old adapter.
        if name == "relay-light":
            reference = next(iter(builds.values())) / name
            _, expected = run(reference, Path(work) / "short.db", True, MESSAGES[-12:])
        for i in range(repeats + 1):
            order = list(builds) if i % 2 == 0 else list(reversed(builds))
            for key in order:
                row, frames = run(builds[key] / name, Path(work) / f"{key}-{i}.db", i == 0)
                if i:
                    samples[key].append(row)
                else:
                    frames_by_build[key] = frames
        if name == "relay-gpu":
            expected = next(iter(frames_by_build.values()))
        for state, target in expected.items():
            actual = frames_by_build["current"][state]
            assert actual == target, (name, state, actual, target)
            if "before" in builds and frames_by_build["before"][state] != target:
                print("Reference differs with full offscreen history", name, state, flush=True)
    for key, rows in samples.items():
        medians = {k: statistics.median(r[k] for r in rows) for k in rows[0]}
        print("RENDER", json.dumps(dict(app=name, build=key, frames=frames_by_build[key],
              driver=os.environ.get("SDL_RENDER_DRIVER", "default") if name == "relay-gpu" else "x11",
              binary_bytes=(builds[key] / name).stat().st_size, medians=medians, samples=rows)), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--before", type=Path, help="directory with reference executables")
    parser.add_argument("--repeats", type=int, default=5)
    parser.add_argument("--software", action="store_true", help="also measure SDL software presentation")
    args = parser.parse_args()
    if args.repeats < 1:
        parser.error("repeats must be positive")
    builds = {"before": args.before} if args.before else {}
    builds["current"] = ROOT / "build"
    print("RENDER_HOST", platform.platform(), platform.python_version(),
          next(l for l in Path("/proc/cpuinfo").read_text().splitlines() if l.startswith("model name")))
    for name in ("relay-light", "relay-gpu"):
        compare(name, builds, args.repeats)
    if args.software:
        # Same SDL binary, separately labelled. Driver-specific blending can
        # round differently, so compare pixels only within each driver.
        os.environ["SDL_RENDER_DRIVER"] = "software"
        compare("relay-gpu", {"current": builds["current"]}, args.repeats)
