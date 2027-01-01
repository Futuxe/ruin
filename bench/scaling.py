"""Controlled Linux CPU and loopback benchmarks of release executables."""
import argparse
from http.server import ThreadingHTTPServer
import json
import os
from pathlib import Path
import platform
import random
from statistics import median
import subprocess as sp
import sys
import tempfile
from threading import Thread

from measure import CC, ROOT, cpu, version
sys.path.insert(0, str(ROOT / "apps"))
from build import build
from test_batch import Handler, ENV


def expected_sum():
    total = 0
    for seed in range(65536):
        x = seed
        for _ in range(48):
            x = 4 * x * (65535 - x) // 65535
        total += x
    return f"{total * 16}\n".encode()


def measure(tmp, port, rust, reps):
    probe = tmp / "probe"
    sp.run([CC, "-O2", "-DRJ_APP_METRICS", "bench/peak.c", "-o", probe], cwd=ROOT, check=True)
    metadata = dict(cpu=cpu(), platform=platform.platform(), cc=version([CC, "--version"]),
                    flags="-std=c11 -O3", libcurl=version(["pkg-config", "--modversion", "libcurl"]),
                    ruin=version([ROOT / "ruin", "--version"]), repeats=reps)
    commands = {"ruin": [ROOT / "ruin", "build", "--speed", "bench/map.rj"]}
    if rust:
        rustc = os.environ.get("RUSTC", "rustc")
        metadata["rust"] = version([rustc, "--version"])
        commands["rust"] = [rustc, "-C", "opt-level=3", "bench/compare/map.rs"]
    cases = {}
    total = expected_sum()
    for name, cmd in commands.items():
        dest = tmp / name
        sp.run([*cmd, "-o", dest], cwd=ROOT, check=True)
        for threads in (1, 4):
            cases[f"{name}/{threads}"] = ([dest, "1048576", str(threads)], total)
    batch = tmp / "batch"
    build("batch", batch)
    urls = [f"http://127.0.0.1:{port}/delay{i}" for i in range(4)]
    for mode, flags in [("serial", ["--serial"]), ("concurrent", [])]:
        cases[mode] = ([batch, *flags, *urls], b"delay0delay1delay2delay3")
    rows = {k: dict(bytes=v[0][0].stat().st_size, wall_ms=[], cpu_ms=[], peak_kib=[]) for k, v in cases.items()}
    keys = list(cases)
    rng = random.Random(487)
    for rep in range(reps + 1):
        rng.shuffle(keys)
        for key in keys:
            cmd, expected = cases[key]
            p = sp.run([probe, *cmd], capture_output=True, timeout=30, check=True, env=ENV)
            if p.stdout != expected:
                raise ValueError(f"{key} output mismatch: {p.stdout!r}")
            if rep:
                wall, used, memory = p.stderr.split()
                rows[key]["wall_ms"].append(float(wall))
                rows[key]["cpu_ms"].append(float(used))
                rows[key]["peak_kib"].append(int(memory))
    summary = {k: {m: median(a) if isinstance(a, list) else a for m, a in row.items()} for k, row in rows.items()}
    return dict(host=metadata, checksum=total.decode().strip(), samples=rows, medians=summary)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--rust", action="store_true")
    parser.add_argument("--repeats", type=int, default=11)
    args = parser.parse_args()
    if args.repeats < 1 or args.out.exists():
        parser.error("use positive repeats and a new output file")
    with tempfile.TemporaryDirectory() as work, ThreadingHTTPServer(("127.0.0.1", 0), Handler) as server:
        worker = Thread(target=server.serve_forever, daemon=True)
        worker.start()
        try:
            result = measure(Path(work), server.server_port, args.rust, args.repeats)
        finally:
            server.shutdown()
            worker.join()
    print("SCALING", json.dumps(result))
    with args.out.open("x", encoding="utf-8") as file:
        json.dump(result, file, indent=2)
        file.write("\n")
