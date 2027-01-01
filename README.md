# Ruin 0.2.0

Ruin is an experimental, statically typed language for small native programs. Put a program in a `.rj` file, check it locally, then compile it with a C11 toolchain. The executable runs without Ruin installed.

```rj
fn main() {
    let answer = 6 * 7;
    print(answer);
}
```

## First run

With Git, Make, a C++17 compiler and GCC or Clang on your PATH, run the following in a Unix shell or Windows MSYS2 UCRT64.

```sh
git clone https://github.com/Futuxe/ruin.git
cd ruin
make -j2
./ruin run examples/hello.rj
./ruin run examples/gcd.rj -- 48 36
./ruin build examples/agents.rj -o pipeline
./pipeline
```

Expect `Hello, Ruin!`, then `12`, then two lines containing `24` and `42`. Use another output name or add `--force` when rebuilding an existing binary.

## Build an app for repeated use

```sh
./ruin check examples/temperatures.rj --resources
./ruin build examples/temperatures.rj --speed -o temperatures
./temperatures
```

Launch the resulting binary directly. The `run` command rebuilds on every invocation. Rebuild existing apps to pick up compiler improvements. The [measurements](bench/performance.md) cover standalone executables, including CPU time and peak resident memory.

## What's new

- Put shared functions and agents in [local modules](examples/lib/temperature.rj). The [temperature converter](examples/temperatures.rj) uses signed arithmetic, a range loop and an agent to process readings.
- Use `bytes` for compact binary data and [block I/O](examples/block_copy.rj). The compiler checks lengths and values.
- Inspect storage before you run. `ruin check examples/squares.rj --resources` reports a 64-byte buffer bound. Add `--max-buffer-bytes 64` to enforce it.
- Try `--speed` for -O3, faster integer formatting and shortcuts for eligible arithmetic loops, or `--size` for a stripped size-optimized binary. The default remains -O2. Each workload can respond differently.
- Mailboxes automatically use narrower storage where the compiler can prove the range of every message. The public message type stays unchanged.

Projects upgrading from 0.1 may need to rename identifiers that collide with [new keywords or builtins](docs/language.md). Unsigned arithmetic still wraps. Signed arithmetic checks overflow.

## Install from source

The CLI is a single C++17 executable. It uses standard libraries and the platform process API. Python 3.9+ is needed only for tests and measurements. Choose a trusted C compiler by setting `CC` to an executable name or path without flags. The default is `cc` on Unix and `gcc` on Windows.

### Linux

On Debian or Ubuntu, install the build tools with `sudo apt install build-essential git python3`. On NixOS with flakes enabled, enter a shell with `nix shell nixpkgs#gcc nixpkgs#gnumake nixpkgs#git nixpkgs#python3`. From the cloned directory run the following.

```sh
make -j2
make test
make install PREFIX="$HOME/.local"
export PATH="$HOME/.local/bin:$PATH"
ruin --version
```

Keep a C compiler on PATH for future builds. On NixOS the compiler and its runtime libraries must remain available, so keep the development shell or add the packages to your environment.

### macOS

Install the Command Line Tools with `xcode-select --install`. Install Python 3 separately if needed for tests. In the repository run the following.

```sh
make -j2 CXX=clang++
make test CC=clang
make install PREFIX="$HOME/.local"
export PATH="$HOME/.local/bin:$PATH"
ruin run examples/squares.rj
```

### Windows

Use the [MSYS2](https://www.msys2.org/) UCRT64 terminal. Update MSYS2 first. Install the packages below, then clone and enter the repository as in First run.

```sh
pacman -S --needed git make mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-python
make -j2 CXX=g++
make test CC=gcc PYTHON=python
make install PREFIX="$HOME/.local"
export PATH="$HOME/.local/bin:$PATH"
ruin.exe run examples/agents.rj
```

For PowerShell include your installation's `ucrt64\bin` and the directory containing `ruin.exe` on PATH. The compiler needs the MinGW runtime DLLs. Native MSVC flags and UTF-16 command-line handling are outside this release.

## What to read next

| Task | Guide |
| --- | --- |
| Learn the syntax and costs | [Language and standard library](docs/language.md) |
| Write a message pipeline | [Agents](docs/agents.md) and [working example](examples/agents.rj) |
| Integrate an editor or coding agent | [CLI and diagnostic schema](docs/cli.md) |
| Understand the design and Blood comparison | [Design](docs/design.md) |
| Reproduce measurements and check regressions | [Benchmarks](bench/README.md) |

## Scope of 0.2

This is a small compiler with local imports, signed and unsigned 64-bit integers, booleans, immutable strings, fixed local buffers and optional cooperative agents. It has no user heap, package manager, networking, floating point, recursion or parallel execution. Input and output use the host C library. Checks cover type errors, array bounds, invalid integer parsing and several resource limits. Programs can still block, exhaust the host stack or loop forever. Run trusted code only.

Use `make test` for the public CLI and runtime suite. The [CI workflow](.github/workflows/test.yml) covers GCC and Clang on Linux, Apple Clang on macOS and MinGW-w64 on Windows. The next priorities are target-specific stack accounting, structured messages and profiling larger real applications.
