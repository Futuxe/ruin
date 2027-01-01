"""Build the optional apps with system development packages and the local compiler."""
import argparse
import os
from pathlib import Path
import shlex
import subprocess as sp

ROOT = Path(__file__).resolve().parents[1]
APPS = {
    "fetch": (["http"], ["libcurl"]),
    "player": (["player"], ["gtk+-3.0", "gstreamer-1.0"]),
    "relay-light": (["x11", "sqlite"], ["x11", "xft", "sqlite3"]),
    "relay": (["window", "sqlite"], ["gtk+-3.0", "sqlite3"]),
}


def flags(packages):
    output = sp.check_output(["pkg-config", "--cflags-only-I", "--libs-only-L", "--libs-only-l",
                              *packages], text=True)
    names = {"-I": "--include", "-L": "--lib-dir", "-l": "--link"}
    # Only ordinary header, library search paths and library names cross the boundary.
    for flag in shlex.split(output):
        if flag[:2] not in names or not flag[2:]:
            raise ValueError(f"unsupported pkg-config flag {flag}")
        yield names[flag[:2]]
        yield flag[2:]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app", choices=APPS)
    parser.add_argument("--force", action="store_true", help="replace an existing build output")
    args = parser.parse_args()
    sources, packages = APPS[args.app]
    compiler = ROOT / ("ruin.exe" if os.name == "nt" else "ruin")
    (ROOT / "build").mkdir(exist_ok=True)
    folder = "relay" if args.app == "relay-light" else args.app
    cmd = [compiler, "build", f"apps/{folder}/main.rj", "--speed", "-o", f"build/{args.app}"]
    for name in sources:
        cmd.extend(["--native", f"apps/native/{name}.c"])
    cmd.extend(flags(packages))
    if args.force:
        cmd.append("--force")
    sp.run(cmd, check=True, cwd=ROOT)


if __name__ == "__main__":
    main()
