"""Measure built applications on Linux. No compilation or Python time inside the probe."""
import argparse
import json
from pathlib import Path
import platform
import random
from statistics import median
import subprocess as sp
import tempfile

if __package__:
    from .measure import CC, ROOT, LIMITS, cpu, oracle, version
else:
    from measure import CC, ROOT, LIMITS, cpu, oracle, version


def workloads():
    count = 16777216
    yield "start", "bench/start.rj", [], b"", b""
    yield "queued", "bench/queued.rj", [str(count)], b"", oracle(count)
    yield "sensors", "bench/sensors.rj", ["1048576"], b"", f"{sum(range(256))*4096}\n".encode()
    decimal = "".join(f"{n}\n" for n in reversed(range(1000000))).encode()
    yield "decimal", "bench/decimal.rj", ["1000000"], b"", decimal
    stream = bytes(range(256)) * 65536
    yield "copy", "examples/copy.rj", [], stream, stream
    yield "block_copy", "examples/block_copy.rj", [], stream, stream


def build(command):
    sp.run(command, cwd=ROOT, timeout=120, check=True)


def measure(tmp, old, reps):
    probe = tmp / "probe"
    build([CC, "-std=c11", "-O2", "-DRJ_APP_METRICS", "bench/peak.c", "-o", probe])
    profile = dict(platform=platform.platform(), cpu=cpu(), cc=version([CC, "--version"]),
                   flags={"default": "-std=c11 -O2", "speed": "-std=c11 -O3"}, harness=1)
    report = dict(profile=profile, repeats=reps, old=version([old, "--version"]),
                  new=version([ROOT / "ruin", "--version"]), samples={}, medians={})
    rng = random.Random(7731)
    src, dest = tmp / "input", tmp / "output"
    for name, program, args, data, expected in workloads():
        src.write_bytes(data)
        bins = {}
        for tag, compiler in (("old", old), ("new", ROOT / "ruin")):
            if tag == "old" and name == "block_copy":
                continue
            for mode in ("default", "speed"):
                key = f"{tag}/{mode}/{name}"
                binary = tmp / key.replace("/", "-")
                # 0.1 did not expose -O3. Feed its ordinary C to the same backend.
                if tag == "old" and mode == "speed":
                    c = binary.with_suffix(".c")
                    build([compiler, "build", program, "--emit-c", "-o", c])
                    build([CC, "-std=c11", "-O3", c, "-o", binary])
                else:
                    flags = ["--speed"] if mode == "speed" else []
                    build([compiler, "build", program, *flags, "-o", binary])
                bins[key] = binary
                report["samples"][key] = dict(run_ms=[], cpu_ms=[], peak_kib=[], bytes=binary.stat().st_size)
        order = list(bins)
        for rep in range(1 + reps * (5 if name == "start" else 1)):
            rng.shuffle(order)
            for key in order:
                with src.open("rb") as stdin, dest.open("wb") as stdout:
                    child = sp.run([probe, bins[key], *args], stdin=stdin, stdout=stdout,
                                   stderr=sp.PIPE, check=True, timeout=60)
                if dest.read_bytes() != expected:
                    raise ValueError(f"{key} output mismatch")
                wall, used, rss = child.stderr.split()
                if int(rss) <= 0:
                    raise RuntimeError("wait4 did not report peak RSS")
                if rep:
                    row = report["samples"][key]
                    row["run_ms"].append(float(wall))
                    row["cpu_ms"].append(float(used))
                    row["peak_kib"].append(int(rss))
        for key in bins:
            report["medians"][key] = {
                k: median(v) if isinstance(v, list) else v for k, v in report["samples"][key].items()}
            print(key, report["medians"][key], flush=True)
    return report


def regressions(before, after):
    if before["profile"] != after["profile"]:
        raise ValueError("use the same host, flags and compiler")
    for key, metrics in before["medians"].items():
        if not key.startswith("new/"):
            continue
        for metric, old in metrics.items():
            value = after["medians"][key][metric]
            absolute, fraction = LIMITS["run_ms" if metric == "cpu_ms" else metric]
            if value - old > max(absolute, old * fraction):
                yield f"{key} {metric}: {old} -> {value}"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--old", required=True, type=Path)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--baseline", type=Path)
    parser.add_argument("--repeats", type=int, default=11)
    args = parser.parse_args()
    if args.repeats < 1 or args.out.exists():
        parser.error("use positive repeats and a new output path")
    baseline = json.loads(args.baseline.read_text()) if args.baseline else None
    with tempfile.TemporaryDirectory() as work:
        result = measure(Path(work), args.old.resolve(), args.repeats)
    with args.out.open("x", encoding="utf-8") as output:
        json.dump(result, output, indent=2)
        output.write("\n")
    if baseline:
        changes = list(regressions(baseline, result))
        if changes:
            raise SystemExit("\n".join(changes))
