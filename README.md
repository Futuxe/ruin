# Ruin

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

## Scope of 0.1

This is a small compiler with single-file programs, unsigned integers, booleans, immutable strings, fixed local buffers and optional cooperative agents. It has no user heap, modules, networking, floating point, recursion or parallel execution. Input and output use the host C library. Checks cover type errors, array bounds, invalid integer parsing and several resource limits. Programs can still block, exhaust the host stack or loop forever. Run trusted code only.

Use `make test` for the public CLI and runtime suite. The [CI workflow](.github/workflows/test.yml) covers GCC and Clang on Linux, Apple Clang on macOS and MinGW-w64 on Windows. The next priorities are stack-budget analysis, richer data types and evaluating additional backends against the same benchmarks.
