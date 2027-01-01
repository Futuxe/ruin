"""One-host comparison of two wrapping u64 recurrences, for Linux x86-64."""
import json
import os
from pathlib import Path
import platform
import random
import shutil
import statistics
import subprocess as sp
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from bench.measure import cpu, oracle

HERE = ROOT / "bench/compare"
CC = os.environ.get("CC", "clang")
RUSTC = os.environ.get("RUSTC", "rustc")
CASES = {'direct': 134217728, 'reduced': 8388608}
REPEATS = 21


def invoke(cmd, cwd=ROOT, expected=None):
    start = time.perf_counter_ns()
    run = sp.run(cmd, cwd=cwd, stdout=sp.PIPE, timeout=180, check=True)
    elapsed = (time.perf_counter_ns() - start) / 1e6
    if expected is not None and run.stdout != expected:
        raise ValueError(f"{cmd}: expected {expected!r}, got {run.stdout!r}")
    return elapsed, run.stdout.decode().strip()


def reference(case, count):
    if case == "direct":
        return oracle(count)
    x = 1
    for i in reversed(range(count)):
        x = ((x * 1664525 + i) % (1 << 64)) % 1000000007
    return f"{x}\n".encode()


def benchmark(tmp, case, iterations):
    os.environ["BLOOD_CPU"] = "x86-64"
    os.environ["BLOOD_CC"] = shutil.which(CC) or CC
    os.environ["CC"] = CC
    package = tmp / "fold"
    shutil.copytree(HERE / "fold", package)
    if case == "reduced":
        shutil.copyfile(HERE / "reduced.blood", package / "main.blood")
    source = "bench/compare/" + case
    # Run 0.1's emitted C under the same compiler flags as the current speed profile.
    raw = tmp / "ruin01.c"
    compilers = {
        "ruin": [str(ROOT / "ruin"), "build", source + ".rj", "--speed"],
        "c": [CC, "-std=c11", "-O3", source + ".c"],
        "rust": [RUSTC, "-C", "opt-level=3", source + ".rs"],
        "blood": ["blood", "build", "--release"],
    }
    # Isolate frontend optimizations from the C compiler's own -O3 passes.
    plain = tmp / "plain.c"
    invoke([str(ROOT / "ruin"), "build", source + ".rj", "--emit-c", "-o", str(plain)])
    compilers["plain"] = [CC, "-std=c11", "-O3", str(plain)]
    old = os.environ.get("RUIN_OLD")
    if old:
        invoke([old, "build", source + ".rj", "--emit-c", "-o", str(raw)])
        compilers["ruin01"] = [CC, "-std=c11", "-O3", str(raw)]
    info = {"case": case, "cpu": cpu(), "platform": platform.platform(), "count": iterations, "runs": REPEATS,
            "BLOOD_CPU": os.environ["BLOOD_CPU"], "cc": CC}
    expected = reference(case, iterations)
    info["checksum"] = expected.decode().strip()
    print("HOST", json.dumps(info), flush=True)
    results = {}
    invoke([CC, "-O2", "bench/peak.c", "-o", str(tmp / "peak")])
    for name, args in compilers.items():
        dest = str(tmp / (name + "-bin"))
        version = invoke([args[0], "--version"])[1].splitlines()[0]
        build, _ = invoke([*args, "-o", dest], package if name == "blood" else ROOT)
        # Compare equally stripped files. Never include a build or strip in runtime samples.
        invoke(["strip", dest])
        for count in (0, 1, 257, 65537):
            invoke([dest, str(count)], expected=reference(case, count))
        invoke([dest, str(iterations)], expected=expected)
        flags = [Path(arg).name if arg in (str(raw), str(plain)) else arg for arg in args[1:]]
        result = dict(version=version, flags=flags, first_build_ms=round(build, 3),
                      stripped_bytes=Path(dest).stat().st_size, run_ms=[], rss_kib=[])
        print("BUILD", name, json.dumps(result), flush=True)
        results[name] = result
    order = list(results)
    rng = random.Random(842)
    for rep in range(REPEATS):
        rng.shuffle(order)
        for name in order:
            cmd = [str(tmp / (name + "-bin")), str(iterations)]
            ms, _ = invoke(cmd, expected=expected)
            results[name]["run_ms"].append(round(ms, 4))
            if rep < 5:
                p = sp.run([str(tmp / "peak"), *cmd], capture_output=True, check=True, timeout=60)
                if p.stdout != expected:
                    raise ValueError("RSS run returned the wrong answer")
                results[name]["rss_kib"].append(int(p.stderr))
    for name, row in results.items():
        row["median_ms"] = statistics.median(row["run_ms"])
        row["median_kib"] = statistics.median(row["rss_kib"]) or None
        print("RESULT", name, json.dumps(row), flush=True)


if __name__ == "__main__":
    for case, iterations in CASES.items():
        with tempfile.TemporaryDirectory() as tmp:
            benchmark(Path(tmp), case, iterations)
