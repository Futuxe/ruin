"""Profile generated executables and the compiler separately on Linux."""
import argparse
import hashlib
import json
from pathlib import Path
import random
from statistics import median
import subprocess as sp
import tempfile

from features import measure
from measure import CC, ROOT, RUIN, version

COUNT = 4194304
LIST = """fn main() {
    let count = parse_u64(arg(0));
    let offset = parse_u64(arg(1));
    list samples: u64 capacity 4194304;
    assert(try_reserve(samples, count));
    for i in 0..count {
        let sample = VALUE;
        push(samples, sample);
    }
    var sum = 0;
    for pass in 0..6 {
        for j in 0..len(samples) {
            sum = sum + samples[j];
        }
    }
    print(sum);
}
"""

SCAN = """fn main() {
    bytes page[32768];
    let n = read_into(page);
    let rounds = parse_u64(arg(0));
    var total = 0;
    for pass in 0..rounds {
        for j in 0..n {
            total = total + page[j];
        }
    }
    print(total);
}
"""


def workloads():
    # Keep a dynamic seed so the complete u64 control cannot be narrowed.
    for bits in (8, 16, 32, 64):
        limit = 1 << bits
        value = "(i + offset)" + (f" % {limit}" if bits < 64 else "")
        groups, tail = divmod(COUNT, limit)
        total = groups * limit * (limit - 1) // 2 + tail * (tail - 1 + 2 * 13) // 2
        yield f"list{bits}", LIST.replace("VALUE", value), [str(COUNT), "13"], b"", total * 6
    data = bytes(range(256)) * 128
    yield "scan", SCAN, ["4096"], data, sum(data) * 4096


def profile(tmp, versions):
    cases, compilers, sources = [], {}, {}
    for name, source, args, stdin, expected in workloads():
        path = tmp / f"{name}.rj"
        path.write_text(source)
        sources[name] = path
        for tag, compiler in versions.items():
            dest = tmp / f"{name}-{tag}"
            sp.run([compiler, "build", path, "--speed", "-o", dest], check=True)
            cases.append((f"{tag}/{name}", [dest, *args], stdin, f"{expected}\n".encode()))
    report = measure(tmp, cases)
    probe = tmp / "probe"
    jobs, rows = {}, {}
    for tag, compiler in versions.items():
        compilers[tag] = dict(version=version([compiler, "--version"]),
                              sha256=hashlib.sha256(compiler.read_bytes()).hexdigest())
        for name in ("list8", "scan"):
            source = sources[name]
            args = [compiler, "build", source, "--speed"]
            emitted = sp.check_output([*args, "--emit-c"])
            for phase in ("emit", "build"):
                key = f"{tag}/{name}/{phase}"
                output = tmp / key.replace("/", "-")
                jobs[key] = [*args, *(["--emit-c"] if phase == "emit" else []), "--force", "-o", output]
                rows[key] = dict(c_bytes=len(emitted), wall_ms=[], cpu_ms=[], peak_kib=[])
    rng = random.Random(231)
    order = list(jobs)
    for i in range(12):
        rng.shuffle(order)
        for key in order:
            p = sp.run([probe, *jobs[key]], check=True, capture_output=True, timeout=30)
            wall, cpu, peak = p.stderr.split()
            if i:
                rows[key]["wall_ms"].append(float(wall))
                rows[key]["cpu_ms"].append(float(cpu))
                rows[key]["peak_kib"].append(int(peak))
    report.update(compilers=compilers, compiler_samples=rows, compiler_medians={
        key: {k: median(v) if isinstance(v, list) else v for k, v in row.items()}
        for key, row in rows.items()})
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--old", type=Path)
    parser.add_argument("--out", type=Path, required=True)
    opt = parser.parse_args()
    versions = {"old": opt.old.resolve()} if opt.old else {}
    versions["new"] = Path(RUIN)
    with tempfile.TemporaryDirectory() as work:
        result = profile(Path(work), versions)
    for section in ("medians", "compiler_medians"):
        for key, row in result[section].items():
            print(key, row)
    with opt.out.open("x", encoding="utf-8") as file:
        json.dump(result, file, indent=2)
        file.write("\n")
