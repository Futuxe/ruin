# Ruin 0.5.1

Ruin is an experimental, statically typed language for native programs with optional C library integration. Put a program in a `.rj` file, check it locally, then compile it with a C11 toolchain. The executable runs without Ruin installed.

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

## Native apps

| App | What runs | Try it |
| --- | --- | --- |
| [Relay](apps/relay/main.rj) | Local channels, posting, search and persistent SQLite history. Choose X11, GTK or SDL with accelerated or software rendering | `python3 apps/build.py relay-light` |
| [Tempo](apps/player/main.rj) | Local audio files, playlist navigation, pause, volume and automatic track changes with GStreamer | `python3 apps/build.py player` |
| [Batch](apps/batch/main.rj) | Up to eight overlapping HTTP or HTTPS GETs with bounded responses | `python3 apps/build.py batch` |
| [Stream](apps/stream/main.rj) | Nonblocking TCP with caller-owned buffers and bounded waits | `python3 apps/build.py stream` |
| [Fetch](apps/fetch/main.rj) | Bounded HTTP and HTTPS GET with libcurl | `python3 apps/build.py fetch` |

See the [app build guide](apps/README.md) for optional Linux packages, NixOS commands, controls and tests. The apps put policy in Ruin and platform calls in explicit C adapters. They use shared system libraries. None of these libraries are required for ordinary programs.

For a low-memory X11 client, start with `relay-light`. If OpenGL runs on the CPU, try `SDL_RENDER_DRIVER=software ./build/relay-gpu`. The [Relay rendering comparison](bench/relay.md) covers typing, scrolling, idle memory, and what happens when you switch channels.

Read the [desktop and scan measurements](bench/desktop.md) for startup, CPU, peak memory, binary sizes and tradeoffs. The older [Rust, Blood and C comparison](bench/performance.md) covers two arithmetic workloads.

## What's new in 0.5.1

- `--speed` keeps [short arithmetic maps](docs/data.md#parallel-processing) on the caller. Rebuild applications to pick up the scheduling change.
- [Agent messages](docs/agents.md#storage) retain compact storage through immutable variables and bounded loop indices. Check `payload_bytes` with `ruin check FILE.rj --resources`.
- The compiler avoids temporary allocations for punctuation and writes fixed-width escapes for international text directly into the generated C.

See [0.5.1 benchmarks and regression checks](bench/tuning.md) for before-and-after measurements and limitations.

## Introduced in 0.5

- Process byte images, ASCII text and signed PCM16 audio in place with [checked bulk operations](docs/language.md#builtins). `--speed` enables target-specific vector code where supported.
- Allocate a scratch region once and reuse it across batches with [scoped arenas](docs/data.md#scoped-arenas). Try `./ruin run examples/arena.rj`.
- Add `--reuse-workers` to `build` or `run` for repeated [parallel maps](docs/data.md#parallel-processing). Threads sleep between calls and retain their stacks.
- Try the [nonblocking TCP adapter](apps/README.md#stream) or `python3 apps/build.py relay-gpu` for the optional [SDL window](apps/README.md#accelerated-sdl-window). The X11 version used the least memory on the virtual display.
- Request repeated builds with `./ruin build examples/temperatures.rj -o temperatures --incremental --force`. Enter `build` on each line. See [the protocol](docs/cli.md#incremental-builds).
- When upgrading, rename identifiers using the new `arena` keyword and declarations named `invert_bytes`, `lower_ascii` or `mix_pcm16`.

See [measurements and limitations](bench/features.md) and the [design](docs/0.5-design.md). The optional adapters require explicit linking. Using these development flags does not install a daemon.

## Introduced in 0.4

The [performance audit](bench/optimization.md) measures the compiler and generated programs separately. It covers faster byte counting under `--speed`, reduced memory during parsing and sparse call-graph storage.

- Group related values in a named struct. Pass one to a function, return it or send it to an agent. The [playlist example](examples/playlist.rj) shows all the data moving by value.
- Use [bounded growable lists](docs/data.md) when a fixed local array is too small. Run `./ruin check examples/playlist.rj --resources --max-list-bytes 512` to enforce a storage budget.
- Apply a checked function to disjoint chunks of a buffer or u64 list with [parallel_map](docs/data.md#parallel-processing). Choose the worker count explicitly. Ordinary code starts no worker threads.
- Overlap requests with the [Batch HTTP client](apps/batch/main.rj), or [package Relay](apps/README.md#package-relay) for Linux, macOS or Windows. Relay skips text filtering when opening an unfiltered channel.
- See [measurements](bench/scaling.md) for CPU time, memory, startup, binary sizes and same-host comparisons. The [design](docs/0.4-design.md) explains the choices.
- When upgrading, rename identifiers using the new keywords `struct` and `list`. Rename any functions or agents named `push`, `try_push`, `try_reserve`, `reserved`, `clear`, `drop_last` or `parallel_map`.

## Introduced in 0.3

- Call trusted C11 libraries through [typed declarations](docs/native.md). Unused declarations need no adapter.
- Borrow mutable arrays in Ruin functions without copying their contents. Use bounded byte search, fill, string insertion and overlapping copies.
- In `--speed` builds, short range loops can check array lengths once and run a simpler loop. The fallback keeps per-access checks when a range might be too long.
- Use `fail("message");` for application errors. Human and JSON diagnostics share a source location and status 4.
- When upgrading, rename identifiers that collide with the new `extern` keyword or new [builtin names](docs/language.md#builtins).

## Introduced in 0.2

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

## Scope of 0.4

This is a small compiler with local imports, signed and unsigned 64-bit integers, booleans, immutable strings, flat records, fixed local buffers, bounded lists, scoped arenas, cooperative agents and scoped parallel map. The core lacks a package manager, floating point, recursion, general async functions, growable strings and a portable GUI toolkit. Native libraries can allocate, block, use threads or perform network I/O. Their costs and safety depend on the adapter. Input and output use the host C library. Checks cover type errors, array bounds, invalid integer parsing and several resource limits. Programs can still block, exhaust the host stack or loop forever. Run trusted code only.

Use `make test` for the public CLI and runtime suite. The [CI workflow](.github/workflows/test.yml) covers GCC and Clang on Linux, Apple Clang on macOS and MinGW-w64 on Windows. The [app workflow](.github/workflows/apps.yml) runs Linux GUI and loopback tests. Next steps include testing on physical GPUs, integrating socket readiness with UI events and tracking native dependencies for incremental builds.
