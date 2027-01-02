"""Measure C source generation for equal-size ASCII and multilingual text."""
import argparse
import hashlib
import json
from pathlib import Path
import platform
import random
from statistics import median
import subprocess as sp
import tempfile

from measure import CC, ROOT, RUIN, cpu, version


def compare(tmp, old):
    probe = tmp / "probe"
    sp.run([CC, "-O2", "-DRJ_APP_METRICS", ROOT / "bench/peak.c", "-o", probe], check=True)
    compilers = {"new": Path(RUIN)}
    if old:
        compilers["old"] = old.resolve()
    rows, commands, outputs = {}, {}, {}
    for case, text in (("ascii", "Upcoming events and unread messages"),
                       ("mixed", "Zażółć gęślą jaźń · 日本語 · Привіт · 🎧")):
        # Keep the byte lengths, token counts and number of literals identical.
        field = (text * (128 // len(text.encode()))).encode().ljust(128, b".")
        source = tmp / (case + ".rj")
        source.write_bytes(b"fn main(){\n" + b"".join(
            b'print("' + field + b" " + str(i).encode() + b'");\n' for i in range(2048)
        ) + b"}\n")
        for label, compiler in compilers.items():
            name = case + "/" + label
            args = [compiler, "build", source, "--emit-c"]
            code = sp.check_output(args, timeout=30)
            if code != outputs.setdefault(case, code):
                raise ValueError(f"{case} emitted C differs")
            rows[name] = dict(input_bytes=source.stat().st_size, c_bytes=len(code),
                              c_sha256=hashlib.sha256(code).hexdigest(),
                              wall_ms=[], cpu_ms=[], peak_kib=[])
            commands[name] = [probe, *args]

    order = list(commands)
    rng = random.Random(7401)
    for rep in range(22):
        rng.shuffle(order)
        for name in order:
            p = sp.run(commands[name], stdout=sp.DEVNULL, stderr=sp.PIPE, check=True, timeout=30)
            wall, used, memory = p.stderr.split()
            if rep:
                rows[name]["wall_ms"].append(float(wall))
                rows[name]["cpu_ms"].append(float(used))
                rows[name]["peak_kib"].append(int(memory))
    metrics = ("wall_ms", "cpu_ms", "peak_kib")
    summary = {k: {m: median(row[m]) for m in metrics} for k, row in rows.items()}
    return dict(cpu=cpu(), platform=platform.platform(), flags="build --emit-c", samples=rows,
                compilers={k: dict(version=version([v, "--version"]),
                                   sha256=hashlib.sha256(v.read_bytes()).hexdigest())
                           for k, v in compilers.items()}, medians=summary)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--old", type=Path)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as work:
        result = compare(Path(work), args.old)
    print(result["medians"])
    with args.out.open("x", encoding="utf-8") as file:
        json.dump(result, file, indent=2)
        file.write("\n")
