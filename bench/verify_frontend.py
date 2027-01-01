"""Compare formatter, resource reports and emitted C for checked-in programs."""
import argparse
from pathlib import Path
import subprocess as sp
import tempfile

from measure import EXE, ROOT, RUIN, version


def output(compiler, file, command):
    p = sp.run([compiler, *command, file], cwd=ROOT, capture_output=True, timeout=30)
    if p.returncode:
        raise RuntimeError(f"{compiler} {file} {command}: {p.stderr!r}")
    return p.stdout, p.stderr


def compare_binaries(old, new, file, speed):
    with tempfile.TemporaryDirectory() as work:
        binaries = []
        for label, compiler in (("old", old), ("new", new)):
            binary = Path(work) / (label + EXE)
            flags = ["--speed"] if speed else []
            sp.run([compiler, "build", file, "-o", binary, *flags], cwd=ROOT, timeout=30, check=True)
            binaries.append(binary.read_bytes())
        if binaries[0] != binaries[1]:
            raise SystemExit(f"binary mismatch for {file}")
        print(file, "identical executable bytes", len(binaries[0]))


def compare(old, new, binaries):
    files = sorted(path.relative_to(ROOT) for glob in (
        "examples/*.rj", "bench/*.rj", "bench/compare/*.rj", "apps/*/main.rj", "apps/batch/check.rj"
    ) for path in ROOT.glob(glob))
    if version([old, "--version"]) == "ruin 0.4.0":
        print("Skipping examples/arena.rj, which requires Ruin 0.5")
        files = [file for file in files if file != Path("examples/arena.rj")]
    for command in (["fmt"], ["check", "--resources"], ["build", "--emit-c"],
                    ["build", "--emit-c", "--speed"]):
        differences = []
        for file in files:
            if output(old, file, command) != output(new, file, command):
                differences.append(file.as_posix())
        print(command, len(files), "programs, differences", differences)
        if binaries and "--emit-c" in command:
            for file in differences:
                compare_binaries(old, new, file, "--speed" in command)
        elif differences and not ("--speed" in command and differences == ["bench/lines.rj"]):
            raise SystemExit("unexpected output difference")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--old", required=True, type=Path)
    parser.add_argument("--new", default=Path(RUIN), type=Path)
    parser.add_argument("--compare-binaries", action="store_true",
                        help="require identical linked binaries when emitted C differs")
    args = parser.parse_args()
    compare(args.old.resolve(), args.new.resolve(), args.compare_binaries)
