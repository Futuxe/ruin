# Ruin 0.4 application benchmarks

These measurements describe [196a80d](https://github.com/Futuxe/ruin/commit/196a80d3e42f1ee1dd7218f32f24810cca1ec1b9). They predate the subsequent byte-count and frontend work. Each table uses a single host. The numbers describe specific inputs, compiler flags and binaries. GUI rendering, playback and production network conditions are outside these tests.

## Parallel computation and concurrent I/O

On Linux with GCC, Python 3, pkg-config and libcurl development files, build Ruin and run the following. Omit `--rust` to skip the optional Rust control.

```sh
make -j5
python3 bench/scaling.py --rust --out build/scaling.json
python3 bench/history.py
```

[scaling.py](scaling.py) builds each executable once. After a warmup it takes 11 interleaved samples per case. [peak.c](peak.c) measures launch through exit, child user plus system CPU time and peak resident memory via wait4. Every run checks stdout. The CPU test generates 1,048,576 u64 elements, applies 48 integer iterations of a logistic map to each, then sums the results. An independent Python reference evaluates all 65,536 distinct seeds. Both languages preallocate, process disjoint contiguous chunks, join and print 35121792288. The single-worker version starts no threads. File bytes are unstripped and exclude shared libraries.

[Hosted Linux run](https://github.com/Futuxe/ruin/actions/runs/53184662072) on Intel Xeon 6975P-C with GCC 13.3, `-std=c11 -O3` through Ruin `--speed`, Rust 1.100.1 with `-C opt-level=3` and libcurl 8.5.0. [Raw samples](ci-04-scaling.json)

| Case | Median wall ms | CPU ms | Peak KiB | Bytes |
| --- | ---: | ---: | ---: | ---: |
| Ruin one worker | 94.98 | 94.88 | 9448 | 16760 |
| Rust one worker | 91.70 | 91.49 | 10244 | 4544976 |
| Ruin four workers | 33.61 | 121.33 | 9828 | 16760 |
| Rust four workers | 32.88 | 116.92 | 10432 | 4544976 |
| Batch serial | 307.91 | 5.04 | 10256 | 17808 |
| Batch concurrent | 80.15 | 4.42 | 10300 | 17808 |

Rust finished the CPU workload slightly sooner on this host. Linking, standard-library packaging and debug information differ. File length cannot establish a general language-size advantage. Parallel execution cost more CPU and increased peak RSS in both cases.

The HTTP comparison uses one Batch executable, a loopback server and four identical-size responses with 75 ms of intentional delay each. It compares waiting serially with overlapping the waits. Server CPU and memory are excluded. Most of the elapsed-time difference comes from waiting on several sockets at once.

On a separate shared AMD EPYC 9V74 Linux host with GCC 14.2 and libcurl 8.14.1, the [same test](linux-scaling.json) took 212.00 and 107.57 ms for one and four Ruin workers. Total CPU went from 210.83 to 305.48 ms. Serial and overlapping HTTP took 339.18 and 96.78 ms with 6144 KiB peak RSS each. Choose parallelism after measuring on the target machine.

## Relay query

[history.py](history.py) extracts both queries from [storage.rj](../apps/relay/storage.rj) and calls them through Python's sqlite3 interface. A memory database has 12,000 rows split over three channels, each message 128 ASCII bytes. The harness verifies the same newest 80 rows and the 512-row search boundary. It times 15 shuffled batches of 200 calls, including fetching the results. With SQLite 3.55 on the AMD host the [median per query](linux-history.json) was 81.09 µs with the original empty search and 58.02 µs with the direct index query. The latter skips lowercasing and searching. This isolates SQL and row materialization. It excludes the Ruin event loop, disk and rendering.

## Special compiler transformation versus ordinary execution

In [this comparison run](https://github.com/Futuxe/ruin/actions/runs/53184662177) on AMD EPYC 9V45, [run.py](compare/run.py) verified every checksum and measured 21 interleaved launches of stripped programs. Ruin used `--speed` with Clang 18.1.3, C used the same compiler at -O3, Rust 1.100.1 used `-C opt-level=3`, and Blood 0.0.26 used `build --release` with BLOOD_CPU=x86-64. [Raw samples and flags](ci-04-comparison.json)

| Median ms | Ruin | C | Rust | Blood |
| --- | ---: | ---: | ---: | ---: |
| Wrapping recurrence, 134,217,728 logical steps | 0.513 | 22.996 | 15.869 | 23.036 |
| Remainder each step, 8,388,608 iterations | 27.615 | 26.706 | 27.913 | 26.694 |

Ruin's [affine transformation](../docs/design.md#native-code-optimizations) replaces the first loop with logarithmic work. Compiling ordinary emitted C at -O3 without that step took 22.963 ms. Do not interpret the transformed row as loop throughput. The second row depends on a remainder after each update, and the shortcut cannot apply. First-build samples in the JSON include cold tool startup and are unsuitable for ranking compilers.

## Initial timings and noise

Two nine-repeat runs of [measure.py](measure.py) at default -O2 are in [first](linux-04.json) and [repeat](linux-04-repeat.json). Both exceeded earlier 0.2 startup thresholds. To investigate, [startup.py](startup.py) compared fresh 0.3 and 0.4 builds on the AMD host with GCC 14.2. Run `python3 bench/startup.py --old /path/to/ruin03 --out build/startup.json`. All four emitted C sources and all four executables had identical hashes between versions. In 101 randomized launches per executable, [median startup](linux-startup.json) was 1.505 vs 1.668 ms for an empty program, 1.538 vs 1.560 ms with one agent. These are measurements of host and launch variation in identical programs. Retain the timing alerts and compare fresh paired runs before assigning a cause.
