"""Build and smoke-test a relocatable Relay archive for the current host."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import plistlib
import shutil
import subprocess as sp
import tempfile

if __package__:
    from .build import APPS, ROOT, build
else:
    from build import APPS, ROOT, build


def stage(root, system, light):
    app = "relay-light" if light else "relay"
    if system == "Darwin":
        base = root / "Relay.app/Contents"
        binary_dir = base / "MacOS"
        base.mkdir(parents=True)
        with (base / "Info.plist").open("wb") as stream:
            plistlib.dump(dict(CFBundleName="Relay", CFBundleExecutable="Relay",
                               CFBundleIdentifier="io.github.futuxe.ruin.relay",
                               CFBundlePackageType="APPL", CFBundleVersion="1",
                               CFBundleShortVersionString="0.4.0"), stream)
    else:
        binary_dir = root / "bin"
    binary_dir.mkdir(parents=True)
    # macOS usually treats Relay and relay as the same file. Keep the
    # launcher and executable distinct even on a case-insensitive volume.
    binary = binary_dir / {"Darwin": "relay-bin", "Windows": "relay.exe"}.get(system, "relay")
    build(app, binary)
    if system == "Windows":
        launch = root / "Relay.cmd"
        launch.write_text('''@echo off
setlocal
if not defined LOCALAPPDATA exit /b 1
if not exist "%LOCALAPPDATA%\\RuinRelay" mkdir "%LOCALAPPDATA%\\RuinRelay" || exit /b 1
"%~dp0bin\\relay.exe" "%LOCALAPPDATA%\\RuinRelay\\history.db"
''', encoding="ascii")
    else:
        launch = (binary_dir if system == "Darwin" else root) / "Relay"
        data = '$HOME/Library/Application Support/RuinRelay' if system == "Darwin" else '${XDG_DATA_HOME:-$HOME/.local/share}/ruin-relay'
        relative = binary.relative_to(launch.parent).as_posix()
        launch.write_text(f'''#!/bin/sh
set -eu
umask 077
dir="{data}"
mkdir -p "$dir"
exec "$(dirname "$0")/{relative}" "$dir/history.db"
''', encoding="ascii")
        launch.chmod(0o755)
    versions = {name: sp.check_output(["pkg-config", "--modversion", name], text=True).strip()
                for name in APPS[app][1]}
    manifest = dict(app=app, platform=system, arch=platform.machine(),
                    binary=binary.relative_to(root).as_posix(), launcher=launch.relative_to(root).as_posix(),
                    sha256=hashlib.sha256(binary.read_bytes()).hexdigest(), system_libraries=versions)
    (root / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    (root / "README.txt").write_text(
        "Run " + ("Relay.app" if system == "Darwin" else launch.name) + " to start Relay.\n"
        "Requires compatible system libraries listed in manifest.json and a graphical session.\n"
        "On Windows, run from a UCRT64 environment with GTK and SQLite DLLs on PATH.\n"
        "The launcher creates an unencrypted history.db in your user data directory.\n"
        "This is an unsigned development package. Third-party libraries are excluded.\n", encoding="utf-8")
    return manifest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--light", action="store_true", help="use X11/Xft on Linux")
    args = parser.parse_args()
    system = platform.system()
    if system not in ("Linux", "Windows", "Darwin") or (args.light and system != "Linux"):
        parser.error("use Linux for --light or a Windows, Linux or macOS host for GTK")
    name = f"Relay-{'Light-' if args.light else ''}{system}-{platform.machine()}"
    out = ROOT / "build"
    out.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        folder = Path(tmp)
        stage_dir = folder / "Relay"
        manifest = stage(stage_dir, system, args.light)
        fmt = "zip" if system == "Windows" else "gztar"
        archive = Path(shutil.make_archive(str(folder / name), fmt, root_dir=folder, base_dir="Relay"))
        unpacked = folder / "test directory"
        shutil.unpack_archive(archive, unpacked)
        root = unpacked / "Relay"
        data = json.loads((root / "manifest.json").read_text(encoding="utf-8"))
        binary = root / data["binary"]
        if data != manifest or not (root / data["launcher"]).is_file():
            raise ValueError("archive manifest or launcher mismatch")
        if hashlib.sha256(binary.read_bytes()).hexdigest() != data["sha256"]:
            raise ValueError("archive executable mismatch")
        result = sp.run([binary, "--self-test"], capture_output=True, timeout=15, check=True)
        if result.stdout.strip() != b"Relay OK":
            raise ValueError("unexpected self-test output")
        dest = out / archive.name
        if dest.exists():
            parser.error(f"{dest} already exists, move it before packaging again")
        os.link(archive, dest)
        print(dest, dest.stat().st_size, json.dumps(manifest))


if __name__ == "__main__":
    main()
