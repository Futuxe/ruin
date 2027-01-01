"""One-host comparison of the same wrapping u64 recurrence, for Linux x86-64."""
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
COUNT = 134217728
REPEATS = 21


def invoke(cmd, cwd=ROOT, expected=None):
    start = time.perf_counter_ns()
    run = sp.run(cmd, cwd=cwd, stdout=sp.PIPE, timeout=180, check=True)
    elapsed = (time.perf_counter_ns() - start) / 1e6
    if expected is not None and run.stdout != expected:
        raise ValueError(f"{cmd}: expected {expected!r}, got {run.stdout!r}")
    return elapsed, run.stdout.decode().strip()


def benchmark(tmp):
    os.environ["BLOOD_CPU"] = "x86-64"
    os.environ["BLOOD_CC"] = shutil.which(CC) or CC
    os.environ["CC"] = CC
    package = tmp / "fold"
    shutil.copytree(HERE / "fold", package)
    # Run 0.1's emitted C under the same compiler flags as the current speed profile.
    raw = tmp / "ruin01.c"
    compilers = {
        "ruin": [str(ROOT / "ruin"), "build", "bench/compare/direct.rj", "--speed"],
        "c": [CC, "-std=c11", "-O3", "bench/compare/direct.c"],
        "rust": [RUSTC, "-C", "opt-level=3", "bench/compare/direct.rs"],
        "blood": ["blood", "build", "--release"],
    }
    old = os.environ.get("RUIN_OLD")
    if old:
        invoke([old, "build", "bench/compare/direct.rj", "--emit-c", "-o", str(raw)])
        compilers["ruin01"] = [CC, "-std=c11", "-O3", str(raw)]
    info = {"cpu": cpu(), "platform": platform.platform(), "count": COUNT, "runs": REPEATS,
            "BLOOD_CPU": os.environ["BLOOD_CPU"], "cc": CC}
    expected = oracle(COUNT)
    info["checksum"] = expected.decode().strip()
    print("HOST", json.dumps(info), flush=True)
    results = {}
    invoke([CC, "-O2", "bench/peak.c", "-o", str(tmp / "peak")])
    for name, args in compilers.items():
        dest = str(tmp / (name + "-bin"))
        version = invoke([args[0], "--version"])[1].splitlines()[0]
        build, _ = invoke([*args, "-o", dest], package if name == "blood" else ROOT)
        # Compare equally stripped files. Never include a build or strip in runtime samples.
        if name in ("ruin", "ruin01", "c") and shutil.which("objdump"):
            # Expose code shape so performance differences can be investigated.
            print(name, invoke(["objdump", "-d", "--disassemble=main", dest])[1], flush=True)
        invoke(["strip", dest])
        for count in (0, 1, 257, 65537):
            invoke([dest, str(count)], expected=oracle(count))
        invoke([dest, str(COUNT)], expected=expected)
        flags = [Path(arg).name if arg == str(raw) else arg for arg in args[1:]]
        result = dict(version=version, flags=flags, first_build_ms=round(build, 3),
                      stripped_bytes=Path(dest).stat().st_size, run_ms=[], rss_kib=[])
        print("BUILD", name, json.dumps(result), flush=True)
        results[name] = result
    order = list(results)
    rng = random.Random(842)
    for rep in range(REPEATS):
        rng.shuffle(order)
        for name in order:
            cmd = [str(tmp / (name + "-bin")), str(COUNT)]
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
    with tempfile.TemporaryDirectory() as tmp:
        benchmark(Path(tmp))
