"""Linux standalone scan with the same block size, optimizer level and input."""
import argparse
import json
from pathlib import Path
import platform
import random
from statistics import median
import subprocess as sp
import tempfile

from measure import CC, ROOT, cpu, version


def compare(old, folder, repeats):
    src = folder / "data"
    with src.open("wb") as stream:
        page = (b"x" * 63 + b"\n") * 256
        for _ in range(4096):
            stream.write(page)
        stream.write(b"x")  # exercise a final partial block
    flags = [CC, "-std=c11", "-O3"]
    compilers = dict(old=[old, "build", "--speed", "bench/lines.rj"],
                     new=[ROOT / "ruin", "build", "--speed", "bench/lines.rj"],
                     c=flags + ["bench/lines.c"])
    probe = folder / "probe"
    sp.run(flags + ["-DRJ_APP_METRICS", "bench/peak.c", "-o", probe], check=True, cwd=ROOT)
    result = dict(platform=platform.platform(), cpu=cpu(), cc=version([CC, "--version"]),
                  flags=flags[1:], old=version([old, "--version"]), new=version([ROOT / "ruin", "--version"]),
                  input_bytes=src.stat().st_size, repeats=repeats, samples={}, medians={})
    for name, cmd in compilers.items():
        dest = folder / name
        sp.run([*cmd, "-o", dest], cwd=ROOT, timeout=60, check=True)
        result["samples"][name] = dict(bytes=dest.stat().st_size, run_ms=[], cpu_ms=[], peak_kib=[])
    order = list(compilers)
    rng = random.Random(2317)
    for rep in range(repeats + 1):
        rng.shuffle(order)
        for name in order:
            with src.open("rb") as stream:
                child = sp.run([probe, folder / name], stdin=stream, capture_output=True,
                               timeout=60, check=True)
            if child.stdout != b"1048576\n":
                raise ValueError(f"{name} returned {child.stdout!r}")
            row = result["samples"][name]
            wall, used, memory = child.stderr.split()
            if rep:
                row["run_ms"].append(float(wall))
                row["cpu_ms"].append(float(used))
                row["peak_kib"].append(int(memory))
    for name, metrics in result["samples"].items():
        result["medians"][name] = {k: median(v) if isinstance(v, list) else v for k, v in metrics.items()}
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--old", required=True, type=Path)
    parser.add_argument("--out", required=True, type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as work:
        result = compare(args.old.resolve(), Path(work), 15)
    print(result["medians"])
    with args.out.open("x", encoding="utf-8") as f:
        json.dump(result, f, indent=2)
        f.write("\n")
