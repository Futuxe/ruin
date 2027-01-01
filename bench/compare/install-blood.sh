#!/bin/sh
# For a fresh, disposable Linux x86-64 benchmark runner only.
set -eu
dest="$1"
version=0.0.26
base="https://github.com/anomalyco/blood/releases/download/v$version"
archive="blood-$version-linux-x86_64.tar.gz"
mkdir -m 755 "$dest"
cd "$dest"
curl -fsSL --retry 2 "$base/$archive" -o "$archive"
curl -fsSL --retry 2 "$base/SHA256SUMS.txt" -o SHA256SUMS.txt
awk -v file="$archive" '$2 == file { print $1 "  " file }' SHA256SUMS.txt > checksum
sha256sum --check checksum
tar -xzf "$archive"
test -x blood
test -s std-store/sysroot.k2
./blood --version
