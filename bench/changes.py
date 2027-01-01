"""Measure compiler memory and stream throughput against a prebuilt Ruin 0.1.0."""
import argparse
import json
from pathlib import Path
import platform
import random
from statistics import median
import subprocess as sp
import tempfile
import time

from measure import ROOT, CC, cpu, version


def timed(command, stdin=None, stdout=sp.PIPE):
    t = time.perf_counter_ns()
    run = sp.run(command, cwd=ROOT, stdin=stdin, stdout=stdout, stderr=sp.PIPE, check=True, timeout=90)
    return (time.perf_counter_ns() - t) / 1e6, run


def measure(old, folder, reps):
    compilers = {"old": old, "new": ROOT / "ruin"}
    probe = folder / "peak"
    timed([CC, "-std=c11", "-O2", "bench/peak.c", "-o", probe])
    report = {"platform": platform.platform(), "cpu": cpu(), "backend": version([CC, "--version"]),
              "flags": "-std=c11 -O2", "repeats": reps, "old": version([old, "--version"]),
              "new": version([ROOT / "ruin", "--version"]), "samples": {}}
    synthetic = folder / "many.rj"
    # Valid unused functions should still be checked. Keep the same input for both releases.
    synthetic.write_text("".join(
        f"fn helper{i}(n:u64)->u64{{let x=n*3;return x+{i};}}\n" for i in range(3000))
        + "fn main(){print(helper7(5));}\n")
    data = folder / "input"
    data.write_bytes(bytes(range(256)) * 65536)
    stream = folder / "output"
    cases = {}
    for key, compiler in compilers.items():
        dest = folder / (key + "-many")
        cases[key + "_check"] = [compiler, "check", synthetic]
        cases[key + "_build"] = [compiler, "build", synthetic, "-o", dest, "--force"]
        for path in ["copy"] + (["block_copy"] if key == "new" else []):
            binary = folder / (key + path)
            timed([compiler, "build", f"examples/{path}.rj", "-o", binary])
            cases[key + "_" + path] = [binary]
        _, c = timed([compiler, "build", synthetic, "--emit-c"])
        report[key + "_c_bytes"] = len(c.stdout)
    order = list(cases)
    rng = random.Random(971)
    for rep in range(reps + 1):
        rng.shuffle(order)
        for key in order:
            cmd = cases[key]
            row = report["samples"].setdefault(key, {"wall_ms": []})
            if key.endswith("copy"):
                with data.open("rb") as src, stream.open("wb") as target:
                    ms, _ = timed(cmd, src, target)
                if data.read_bytes() != stream.read_bytes():
                    raise RuntimeError(f"copy mismatch in {key}")
                row["binary_bytes"] = cmd[0].stat().st_size
            else:
                ms, _ = timed(cmd)
                if key.endswith("build"):
                    if timed([cmd[-2]])[1].stdout.strip() != b"22":
                        raise RuntimeError(f"incorrect result in {key}")
                else:
                    _, peak = timed([probe, *cmd])
                    if rep:
                        row.setdefault("peak_kib", []).append(int(peak.stderr))
            if rep:
                row["wall_ms"].append(round(ms, 4))
    report["medians"] = {k: {m: median(a) if isinstance(a, list) else a for m, a in row.items()}
                         for k, row in report["samples"].items()}
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--old", required=True, type=Path)
    parser.add_argument("--out", type=Path)
    parser.add_argument("--repeats", type=int, default=11)
    args = parser.parse_args()
    if args.repeats < 1 or (args.out and args.out.exists()):
        parser.error("use positive repeats and a new output path")
    with tempfile.TemporaryDirectory() as tmp:
        report = measure(args.old.resolve(), Path(tmp), args.repeats)
    print(json.dumps({k: v for k, v in report.items() if k != "samples"}, indent=2))
    if args.out:
        with args.out.open("x", encoding="utf-8") as f:
            json.dump(report, f, indent=2)
            f.write("\n")
