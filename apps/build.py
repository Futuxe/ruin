"""Build the optional apps with system development packages and the local compiler."""
import argparse
import os
from pathlib import Path
import shlex
import subprocess as sp

ROOT = Path(__file__).resolve().parents[1]
APPS = {
    "stream": (["tcp"], []),
    "batch": (["multi"], ["libcurl"]),
    "batch-check": (["multi"], ["libcurl"]),
    "fetch": (["http"], ["libcurl"]),
    "player": (["player"], ["gtk+-3.0", "gstreamer-1.0"]),
    "relay-gpu": (["sdl", "sqlite"], ["sdl2", "SDL2_ttf", "sqlite3"]),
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


def build(app, output, force=False):
    sources, packages = APPS[app]
    compiler = ROOT / ("ruin.exe" if os.name == "nt" else "ruin")
    folder = "relay" if app in ("relay-light", "relay-gpu") else app
    entry = "batch/check" if app == "batch-check" else f"{folder}/main"
    cmd = [compiler, "build", f"apps/{entry}.rj", "--speed", "-o", output]
    for name in sources:
        cmd.extend(["--native", f"apps/native/{name}.c"])
    if packages:
        cmd.extend(flags(packages))
    if app == "stream" and os.name == "nt":
        cmd.extend(["--link", "ws2_32"])
    if force:
        cmd.append("--force")
    sp.run(cmd, check=True, cwd=ROOT)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app", choices=APPS)
    parser.add_argument("--force", action="store_true", help="replace an existing build output")
    args = parser.parse_args()
    (ROOT / "build").mkdir(exist_ok=True)
    build(args.app, f"build/{args.app}", args.force)


if __name__ == "__main__":
    main()
