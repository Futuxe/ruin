"""Investigate short-command timing alerts with paired, interleaved launches."""
import argparse
import json
from pathlib import Path
import platform
import random
from statistics import median
import tempfile

from measure import CC, ROOT, cpu, run, version


def compare(old, new, tmp):
    cases = {}
    report = dict(platform=platform.platform(), cpu=cpu(), cc=version([CC, "--version"]),
                  flags="-std=c11 -O2", samples_ms={}, median_ms={})
    for tag, compiler in (("old", old), ("new", new)):
        report[tag] = version([compiler, "--version"])
        for name in ("start", "start_agent", "direct", "queued"):
            cases[f"{tag}/{name}/check"] = [compiler, "check", f"bench/{name}.rj"]
        for name in ("start", "start_agent"):
            cases[f"{tag}/{name}/build"] = [compiler, "build", f"bench/{name}.rj",
                                            "--force", "-o", tmp / (tag + name)]
    order = list(cases)
    rng = random.Random(127)
    for rep in range(52):
        rng.shuffle(order)
        for tag in order:
            if tag.endswith("build") and rep > 21:
                continue
            elapsed, _ = run(cases[tag])
            if rep:
                report["samples_ms"].setdefault(tag, []).append(elapsed)
    report["median_ms"] = {k: median(v) for k, v in report["samples_ms"].items()}
    for name in ("start", "start_agent"):
        report[f"identical_{name}_binary"] = ((tmp / ("old" + name)).read_bytes() ==
                                              (tmp / ("new" + name)).read_bytes())
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--old", required=True, type=Path)
    parser.add_argument("--new", default=ROOT / "ruin", type=Path)
    parser.add_argument("--out", required=True, type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as work:
        result = compare(args.old.resolve(), args.new.resolve(), Path(work))
    print(result["median_ms"])
    with args.out.open("x", encoding="utf-8") as file:
        json.dump(result, file, indent=2)
        file.write("\n")
