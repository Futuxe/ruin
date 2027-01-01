"""Measure request-to-artifact latency against a new Ruin process per request."""
import argparse
import json
from pathlib import Path
import platform
import random
from statistics import median
import subprocess as sp
import tempfile
from time import perf_counter_ns

from measure import CC, EXE, RUIN, cpu, version


def compare(work):
    rng = random.Random(143)
    main, lib, bulk = (work / f"{name}.rj" for name in ("main", "lib", "bulk"))
    body = 'import "lib.rj"; import "bulk.rj"; fn main(){print(value());}'
    main.write_text(body)
    bulk.write_text("\n".join(f"fn unused{i}(x:u64)->u64{{return x+{i};}}" for i in range(1000)))
    value = 10
    lib.write_text(f"fn value()->u64{{return {value};}}")
    outputs = {tag: work / (tag+EXE) for tag in ("fresh", "session")}
    args = [RUIN, "build", main, "--speed", "--force", "-o"]
    times = {}
    with sp.Popen([*args, outputs["session"], "--incremental"], text=True,
                  stdin=sp.PIPE, stdout=sp.PIPE) as p:
        try:
            def trial(case, counts, record=True):
                order = list(outputs)
                rng.shuffle(order)
                for tag in order:
                    path = outputs[tag]
                    start = perf_counter_ns()
                    if tag == "fresh":
                        sp.run([*args, path], check=True, timeout=30, stdout=sp.PIPE)
                    else:
                        p.stdin.write("build\n")
                        p.stdin.flush()
                        response = p.stdout.readline()
                    ms = (perf_counter_ns() - start) / 1e6
                    if tag == "session":
                        row = json.loads(response)
                        if (row["status"], row["parsed"], row["reused"], row["backend"]) != counts:
                            raise ValueError(row)
                    if sp.check_output([path], timeout=10, text=True) != f"{value}\n":
                        raise ValueError("unexpected program output")
                    if record:
                        times.setdefault(case+"/"+tag, []).append(ms)

            trial("initial", (0, 3, 0, True))
            for i in range(11):
                trial("unchanged", (0, 0, 3, False))
                main.write_text(body + f" // edit {i}")
                trial("comment", (0, 1, 2, False))
                value += 1
                lib.write_text(f"fn value()->u64{{return {value};}}")
                trial("code", (0, 1, 2, True))
            status = Path(f"/proc/{p.pid}/status")
            peak = None
            if status.exists():
                peak = int(next(s.split()[1] for s in status.read_text().splitlines() if s.startswith("VmHWM:")))
        finally:
            p.stdin.close()
        if p.wait(timeout=10):
            raise RuntimeError("session failed")
    return dict(cpu=cpu(), platform=platform.platform(), cc=version([CC, "--version"]),
                ruin=version([RUIN, "--version"]), flags="--speed --force", session_peak_kib=peak,
                samples_ms=times, medians_ms={k: median(v) for k, v in times.items()})


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as work:
        result = compare(Path(work))
    print(result["medians_ms"], result["session_peak_kib"])
    with args.out.open("x", encoding="utf-8") as file:
        json.dump(result, file, indent=2)
        file.write("\n")
