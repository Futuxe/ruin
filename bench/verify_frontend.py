"""Compare formatter, resource reports and emitted C for checked-in programs."""
import argparse
from pathlib import Path
import subprocess as sp

from measure import ROOT, RUIN


def output(compiler, file, command):
    p = sp.run([compiler, *command, file], cwd=ROOT, capture_output=True, timeout=30)
    if p.returncode:
        raise RuntimeError(f"{compiler} {file} {command}: {p.stderr!r}")
    return p.stdout, p.stderr


def compare(old, new):
    files = sorted(path.relative_to(ROOT) for glob in (
        "examples/*.rj", "bench/*.rj", "bench/compare/*.rj", "apps/*/main.rj", "apps/batch/check.rj"
    ) for path in ROOT.glob(glob))
    for command in (["fmt"], ["check", "--resources"], ["build", "--emit-c"],
                    ["build", "--emit-c", "--speed"]):
        differences = []
        for file in files:
            if output(old, file, command) != output(new, file, command):
                differences.append(file.as_posix())
        print(command, len(files), "programs, differences", differences)
        if differences and not ("--speed" in command and differences == ["bench/lines.rj"]):
            raise SystemExit("unexpected output difference")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--old", required=True, type=Path)
    parser.add_argument("--new", default=Path(RUIN), type=Path)
    args = parser.parse_args()
    compare(args.old.resolve(), args.new.resolve())
