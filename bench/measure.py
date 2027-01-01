"""Measure standalone programs and cold CLI invocations with a matched C control."""
import argparse
import json
import os
from pathlib import Path
import platform
import random
from statistics import median
import subprocess
import sys
import tempfile
from time import perf_counter_ns

ROOT = Path(__file__).resolve().parents[1]
CC = os.environ.get("CC") or ("gcc" if os.name == "nt" else "cc")
EXE = ".exe" if os.name == "nt" else ""
RUIN = str(ROOT / ("ruin" + EXE))
CASES = ("start", "start_agent", "direct", "queued")
# Minimum absolute increase and fractional tolerance. Both must be exceeded.
LIMITS = {"check_ms": (0.5, .30), "build_ms": (5, .25), "run_ms": (0.3, .20),
          "peak_kib": (128, .15), "bytes": (128, .03), "agent_ns": (0.5, .30)}


def run(cmd, expected=b""):
    start = perf_counter_ns()
    p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, cwd=ROOT, timeout=120)
    ms = (perf_counter_ns() - start) / 1e6
    if p.returncode or p.stdout.replace(b"\r\n", b"\n") != expected:
        raise RuntimeError(f"{cmd}: status {p.returncode}, output {p.stdout!r}, errors {p.stderr!r}")
    return ms, p.stderr


def version(cmd):
    return subprocess.check_output(cmd, cwd=ROOT, text=True).splitlines()[0]


def cpu():
    if sys.platform == "linux":
        for line in Path("/proc/cpuinfo").read_text().splitlines():
            if line.startswith("model name"):
                return line.split(":", 1)[1].strip()
    if sys.platform == "darwin":
        return version(["sysctl", "-n", "machdep.cpu.brand_string"])
    return platform.processor() or platform.machine()


def oracle(count):
    value = 1
    for i in reversed(range(count)):
        value = (value * 1664525 + i) & ((1 << 64) - 1)
    return f"{value}\n".encode()


def measure(args, tmp):
    flags = ["-std=c11", "-Os" if args.size else "-O2"]
    if args.size and sys.platform in ("win32", "linux", "darwin"):
        flags.append("-Wl,-x" if sys.platform == "darwin" else "-s")
    profile = dict(platform=platform.platform(), cpu=cpu(), machine=platform.machine(),
                   compiler=version([CC, "--version"]), flags=flags,
                   count=args.count, harness=1)
    probe = None
    if sys.platform in ("linux", "darwin"):
        probe = str(tmp / "peak")
        run([CC, "-std=c11", "-O2", "bench/peak.c", "-o", probe])
    expected = oracle(args.count)
    cases = {}
    samples = {}
    for case in CASES:
        work = case in ("queued", "direct")
        for lang in ("ruin", "c"):
            tag = lang + "/" + case
            dest = str(tmp / (lang + "_" + case + EXE))
            src = "bench/" + case
            if lang == "ruin":
                build = [RUIN, "build", src + ".rj", "-o", dest, "--force"]
                if args.size:
                    build.append("--size")
            else:
                build = [CC, *flags, src + ".c", "-o", dest]
            binary = [dest] + ([str(args.count)] if work else [])
            output = expected if work else b""
            cases[tag] = (build, binary, output)
            run(build)
            run(binary, output)
            samples[tag] = dict(build_ms=[], run_ms=[], bytes=[Path(dest).stat().st_size])
            if lang == "ruin":
                samples[tag]["check_ms"] = []
            if probe:
                samples[tag]["peak_kib"] = []
    rng = random.Random(971)
    order = list(cases)
    for rep in range(args.repeats):
        rng.shuffle(order)
        for tag in order:
            build, binary, output = cases[tag]
            row = samples[tag]
            row["build_ms"].append(run(build)[0])
            if "check_ms" in row:
                row["check_ms"].append(run([RUIN, "check", build[2]])[0])
            if probe:
                rss = int(run([probe, *binary], output)[1])
                if rss <= 0:
                    raise RuntimeError("wait4 reported unavailable peak RSS")
                row["peak_kib"].append(rss)
        # Interleave independent launches. Short startup probes get extra samples.
        for j in range(5):
            rng.shuffle(order)
            for tag in order:
                if j and "start" not in tag:
                    continue
                _, binary, output = cases[tag]
                samples[tag]["run_ms"].append(run(binary, output)[0])
    summary = {k: {m: median(a) for m, a in row.items()} for k, row in samples.items()}
    for lang in ("ruin", "c"):
        q, d = (summary[lang + "/" + name] for name in ("queued", "direct"))
        q["agent_ns"] = (q["run_ms"] - d["run_ms"]) * 1e6 / args.count
    return dict(profile=profile, repeats=args.repeats, ruin=version([RUIN, "--version"]),
                python=platform.python_version(), checksum=expected.decode().strip(),
                medians=summary, samples=samples)


def compare(old, new):
    if old["profile"] != new["profile"]:
        raise ValueError("use a baseline from this host with the same compiler, flags and count")
    changes = []
    for case, metrics in old["medians"].items():
        if not case.startswith("ruin/"):
            continue
        for metric, before in metrics.items():
            after = new["medians"][case][metric]
            absolute, fraction = LIMITS[metric]
            if after - before > max(absolute, abs(before) * fraction):
                changes.append(f"{case} {metric}: {before:.3f} -> {after:.3f}")
    return changes


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path)
    parser.add_argument("--baseline", type=Path)
    parser.add_argument("--count", type=int, default=16777216)
    parser.add_argument("--repeats", type=int, default=9)
    parser.add_argument("--size", action="store_true")
    args = parser.parse_args()
    if min(args.count, args.repeats) < 1:
        parser.error("count and repeats must be positive")
    if args.out and args.out.exists():
        parser.error("choose a new path for --out")
    old = json.loads(args.baseline.read_text()) if args.baseline else None
    with tempfile.TemporaryDirectory() as directory:
        result = measure(args, Path(directory))
    print(json.dumps(result["profile"], indent=2))
    print(json.dumps(result["medians"], indent=2))
    if args.out:
        with args.out.open("x", encoding="utf-8") as f:
            json.dump(result, f, indent=2)
            f.write("\n")
    if old:
        changes = compare(old, result)
        if changes:
            print("Thresholds exceeded. Repeat under comparable load.", *changes, sep="\n")
            sys.exit(1)
