"""Paired default-profile startup probes for two compatible Ruin compilers."""
import argparse
import hashlib
import json
from pathlib import Path
import platform
import random
from statistics import median
import subprocess as sp
import tempfile

from measure import CC, ROOT, cpu, version


def compare(tmp, old):
    rng = random.Random(4601)
    probe = tmp / "probe"
    sp.run([CC, "-O2", "-DRJ_APP_METRICS", "bench/peak.c", "-o", probe], cwd=ROOT, check=True)
    compilers = dict(old=old, new=ROOT / "ruin")
    output = dict(cpu=cpu(), platform=platform.platform(), cc=version([CC, "--version"]),
                  flags="-std=c11 -O2", samples={}, medians={}, hashes={},
                  versions={k: version([v, "--version"]) for k, v in compilers.items()})
    for case in ("start", "start_agent", "direct", "queued"):
        file = f"bench/{case}.rj"
        hashes = output["hashes"][case] = {}
        for tag, compiler in compilers.items():
            dest = tmp / f"{case}_{tag}"
            cmd = [compiler, "build", file]
            source = sp.check_output([*cmd, "--emit-c"], cwd=ROOT)
            sp.run([*cmd, "-o", dest], cwd=ROOT, check=True)
            hashes[tag] = dict(c_sha256=hashlib.sha256(source).hexdigest(),
                               binary_sha256=hashlib.sha256(dest.read_bytes()).hexdigest())
            if case.startswith("start"):
                output["samples"][dest.name] = []
    order = list(output["samples"])
    for rep in range(102):
        rng.shuffle(order)
        for tag in order:
            p = sp.run([probe, tmp / tag], capture_output=True, timeout=30, check=True)
            if p.stdout:
                raise ValueError(f"{tag}: unexpected startup output")
            if rep:
                output["samples"][tag].append(float(p.stderr.split()[0]))
    output["medians"] = {k: median(v) for k, v in output["samples"].items()}
    return output


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--old", required=True, type=Path)
    parser.add_argument("--out", required=True, type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as work:
        result = compare(Path(work), args.old.resolve())
    print(result["medians"])
    for case, values in result["hashes"].items():
        print(case, "identical C and binaries" if values["old"] == values["new"] else "different builds")
    with args.out.open("x", encoding="utf-8") as file:
        json.dump(result, file, indent=2)
        file.write("\n")
