# Ruin 0.5 measurements

These results use 0.5.0. For the original worker comparison run `features.py` at [f70d4da](https://github.com/Futuxe/ruin/tree/f70d4da6dd83919e0fbd2fab6c6fef96e423d643). The [0.5.1 report](tuning.md) explains the updated scheduling and separates the threaded control from the short map.

The [0.4.0 baseline](https://github.com/Futuxe/ruin/commit/267560caa9d06cb41ce4748073de7d59d1efa4ea) precedes the [runtime changes](https://github.com/Futuxe/ruin/commit/ce64774baa67b8d91d0b6c300dbd519b5530a803), [native adapters](https://github.com/Futuxe/ruin/commit/384b1887b6399664e90b629a1b664995c7016306) and [incremental compiler](https://github.com/Futuxe/ruin/commit/ac9679aafb3fec6358a250dc9498cb56f04bb8e4). The [design](../docs/0.5-design.md) explains the choices. Results are medians on shared hosts. Timing varied significantly between runs. Keep comparisons within a run.

## Generated applications

The local host reported an AMD EPYC 9V74, Linux 6.18.64 x86-64, glibc 2.41, Debian GCC and G++ 14.2.0 and Python 3.12.16. Make built the compiler as C++17 with `-O2`. We used unpinned CPUs, warm filesystem caches and new application processes. [features.py](features.py) and [streams.py](streams.py) use `--speed` or its C equivalent `-std=c11 -O3`. Each script shuffles case order, skips one warm-up per case and checks stdout on every launch. The [native launcher](peak.c) measures fork to exit, user plus system CPU and wait4 peak RSS. Binary bytes exclude shared libraries. RSS includes process overhead and can miss sub-page differences, OS buffers and reserved stacks.

| Workload, 11 launches each | Control → candidate | Wall ms | CPU ms | Peak KiB | Executable bytes |
| --- | --- | ---: | ---: | ---: | ---: |
| Invert pixel bytes | portable → SSE2 | 16.20 → 21.76 | 16.04 → 21.52 | 640 → 640 | 16608 → 16608 |
| Lowercase ASCII | portable → SSE2 | 265.76 → 21.85 | 264.95 → 21.45 | 640 → 640 | 16608 → 16608 |
| Saturating PCM16 mix | portable → SSE2 | 232.89 → 19.29 | 230.43 → 18.80 | 640 → 640 | 16600 → 16600 |
| Temporary lists | grow → reserve → arena | 33.55 → 10.62 → 4.70 | 32.75 → 10.19 → 3.77 | 384 throughout | 16440 → 16488 → 16440 |
| Repeated maps | fresh → reused threads | 122.90 → 39.26 | 83.57 → 24.45 | 640 → 640 | 16592 → 17424 |
| Delayed TCP replies | one → four in flight | 171.37 → 45.54 | 3.83 → 2.99 | 512 → 512 | 17280 → 17280 |

Read the [media, allocation and map samples](05/features.json) and [TCP samples](05/streams.json). These are choices within 0.5. The baseline compiler lacks these new primitives.

- Media processes the same 16 KiB block 16,384 times, 256 MiB total per case, including a copy on each iteration. Output includes the final block and a running checksum. The control builds identical generated C with `-DRJ_SCALAR`, which still permits compiler vectorization. Rebuilding the two inversion binaries gave identical bytes with GCC here. The first run even reversed their timing order. There is no demonstrated gain for inversion. ASCII folding and signed little-endian mixing are specialized kernels. These numbers say nothing about decoding, Unicode or full media applications.
- Each list test fills and samples 250,000 batches of 32 u64 elements. The arena uses one 256-byte allocation and rewinds each iteration. Its advantage here comes from avoiding repeated allocation and growth. The static capacity must fit, including alignment.
- The worker test runs 200 four-way increments on the same 2,048-element buffer, then checks the sum. Both versions perform the same maps. The pool still waits at each barrier. It retains up to three extra threads in this workload. At the earlier worker milestone the same test took 60.38 → 37.70 ms. Scheduling costs are variable.
- The TCP test uses the same binary for four one-byte echoes with an artificial 40 ms server delay per connection. The concurrent case overlaps those waits. Server resources are outside the client measurements. This experiment measures latency hiding on loopback. It cannot establish Internet throughput.

## Development builds

[Incremental builds](../docs/cli.md#incremental-builds) cache parsed modules and one linked artifact. [incremental.py](incremental.py) uses a main file, one imported function and another import with 1,000 unused functions. A new process and a live session receive identical inputs in shuffled order under `--speed --force`. We time launches or requests through publication, including pipe and process overhead. We verify the cache counters and run each artifact outside the timed interval. The first request is reported separately. Each subsequent case has 11 samples per run.

| Edit | First run, fresh → session ms | Repeat, fresh → session ms | Modules reused | C compiler |
| --- | ---: | ---: | ---: | --- |
| First build, single observation | 155.21 → 212.47 | 105.11 → 67.83 | 0 | Invoked |
| Unchanged | 104.47 → 1.76 | 79.77 → 2.11 | 3 | Skipped |
| Trailing comment | 124.47 → 2.68 | 84.02 → 1.67 | 2 | Skipped |
| Changed return value in import | 111.42 → 96.59 | 85.13 → 82.41 | 2 | Invoked |

The [first](05/incremental.json) and [second](05/incremental-repeat.json) sessions each reported 3,644 KiB high-water RSS for the driver through Linux /proc, excluding compiler children. Unchanged builds save backend work. Real code edits still require whole-program checking, C generation and a fresh link. The observed advantage on code edits was small in the repeat. Ordinary builds do not keep the cache. The compiler executable grew from 482,440 to 535,528 bytes across the six changes.

## Desktop and comparison controls

A separate [Linux CI job](https://github.com/Futuxe/ruin/actions/runs/53217439458/job/164799998776) ran Relay on an AMD EPYC 7763, Ubuntu 24.04, GCC 13.3.0 with `--speed`, SDL 2.30.0, GTK 3.24.41 and SQLite 3.45.1. [Raw CI data](05/ci.json) includes a first interactive run and five measured restarts of each backend. [test_relay.py](../apps/test_relay.py) posts, searches, switches channels, verifies SQLite rows and reopens the same database. Visibility includes polling for a window with the expected title and count. Idle CPU is measured over two seconds at 10 ms resolution. VmHWM covers the client process. External display-server and GPU memory are excluded.

| Renderer | Visible ms | Peak KiB | Idle CPU ms | Executable bytes |
| --- | ---: | ---: | ---: | ---: |
| X11/Xft | 43.57 | 8332 | 0 | 36768 |
| GTK | 98.78 | 80256 | 0 | 32528 |
| SDL OpenGL via software Mesa | 126.62 | 122880 | 0 | 32296 |

All three used Xvfb. A measured zero means no tick was observed during that interval. SDL requested an accelerated API but the workflow forced CPU rendering. X11 was the lowest-memory option here. Physical GPU performance and SDL integration on macOS and Windows remain unverified.

The same job ran [scaling.py](scaling.py) with [Ruin](map.rj) and [Rust](compare/map.rs) on 1,048,576 u64 values, 48 recurrence steps each, one map with fresh threads and a verified checksum. GCC `-O3` and rustc 1.100.1 `-C opt-level=3` gave 130.01 and 130.34 ms respectively with one worker, then 42.28 and 43.27 ms with four workers over 11 launches. Four-worker RSS was 9,700 and 10,360 KiB. These close timings do not establish an overall winner or measure the new worker pool. No equivalent Blood program was run for these six features. Earlier comparisons have [different workloads](performance.md).

## Regression checks by milestone

Each row links the raw regression data including threshold alerts. We ran `make test`, [measure.py](measure.py) at 1,048,577 items and three repeats with C controls, [changes.py](changes.py) at five paired repeats and [lines.py](lines.py) with 15 interleaved repetitions at every step. The check and build columns use 3,000 functions plus main at `-O2`. The scan reads 64 MiB plus one byte at `-O3`. Each scan pair compares the frozen 0.4 compiler and the candidate on the same host. Stage snapshots include the local compiler digest. The first three changes share a GitHub commit, as do the next two.

| Stage and raw data | Tests passed | Compiler bytes | Check ms | Check KiB | Build ms | Scan old → new ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [0.4 baseline](05/stage-base.json) | 69 | 482440 | 27.03 | 7888 | 95.71 | 25.98 → 26.54 |
| [SIMD](05/stage-simd.json) | 71 | 490952 | 34.37 | 7896 | 119.91 | 26.24 → 25.51 |
| [Arena](05/stage-arena.json) | 73 | 511560 | 31.24 | 7956 | 132.72 | 22.05 → 24.49 |
| [Worker reuse](05/stage-pool.json) | 74 | 515656 | 25.91 | 7984 | 103.42 | 22.54 → 22.46 |
| [TCP](05/stage-tcp.json) | 77 | 515656 | 26.34 | 7996 | 118.41 | 26.95 → 24.37 |
| [SDL](05/stage-sdl.json) | 77 | 515656 | 30.21 | 7880 | 134.71 | 35.55 → 27.23 |
| [Incremental](05/stage-incremental.json) | 80 | 535528 | 33.21 | 7156 | 101.30 | 27.13 → 22.61 |

- `src/simd.cpp` and `src/builtins.cpp` implement the media paths. Tests compare every prefix through 260 bytes against a Python oracle, including saturated and aliased samples, and check errors and helper exclusion.
- `src/data.cpp`, `src/runtime.cpp` and the parser implement scoped arena storage. Tests cover alignment, exhaustion, stack rewinds, bounds and escaping values. `src/parallel.cpp` implements worker reuse. The test varies kernel, worker count and input length repeatedly.
- `apps/native/tcp.c` and `apps/stream` add nonblocking sockets. `tests/test_tcp.py` checks two connections with a server barrier, invalid arguments, EOF and binary responses. `apps/native/sdl.c` shares Relay's existing window interface. Its interaction checks run separately in the app workflow.
- `src/project.cpp`, `src/syntax.hpp`, `src/compile.cpp` and `src/main.cpp` retain immutable module trees and manage the session. `tests/test_incremental.py` covers edited outputs, restored timestamps, import and typing failures, recovery, cleanup and invalid requests. All 80 tests also passed locally with GCC undefined-behavior checks in the compiler and generated C.

### Follow-up on alerts

The three-repeat screens were noisy, with 11 timing alerts at the final milestone. We repeated the ordinary probes for nine runs each, first [0.4](05/old.json) then [0.5](05/new.json). Four metrics crossed the existing thresholds.

| Alert | Old → new | Investigation |
| --- | ---: | --- |
| Minimal build | 60.42 → 76.56 ms | 73.34 → 63.27 ms in 21 interleaved runs |
| Check minimal agent program | 2.98 → 4.85 ms | 4.64 → 4.84 ms in 51 interleaved runs |
| Check direct recurrence | 3.31 → 4.75 ms | 4.81 → 4.41 ms in 51 interleaved runs |
| Estimated extra ns per message | 2.32 → 3.67 | Both direct and queued executables have matching SHA-256 across versions. This metric subtracts two process medians |

None of the three CLI alerts persisted above threshold in the [paired follow-up](05/short.json). [Startup probes](05/startup.json) verified byte-identical C and binaries on all four default-profile programs. Over 101 interleaved launches, ordinary startup measured 1.77 → 1.48 ms and agent startup 1.47 → 1.53 ms. The nine-run direct and queued programs were 16,288 and 16,352 bytes, both at 512 KiB peak RSS in both releases. The identical binaries illustrate how much the host can move these numbers.

On the synthetic project, checking used 8,000 → 7,152 KiB in the [11-run comparison](05/changes.json) and 8,000 → 7,136 KiB in the [21-run repeat](05/changes-repeat.json). Retaining each module's declarations removes a second vector of moved declarations. Check latency changed from 28.37 → 33.98 ms in the first comparison and 27.56 → 26.24 ms in the repeat. Full builds changed from 118.04 → 98.20 ms and 102.23 → 106.09 ms. Neither timing result establishes a consistent one-shot compiler speedup.

[verify_frontend.py](verify_frontend.py) checked 24 shared programs. Formatter and resource outputs matched on all 24. In both profiles, `bench/map.rj` and `examples/playlist.rj` emitted different C text due to redundant parentheses in the list capacity check and a moved worker definition. GCC generated identical executable bytes for each pair. The new arena example needs 0.5 and has separate tests.

## Reproduce

Run from the root of a clean 0.5 checkout on Linux. Use a fresh output directory. Set CC and CXX to the same compiler versions for both builds. The final baseline command exits 1 on threshold alerts. Preserve those samples and run the paired checks even after an alert.

```sh
export CC=cc CXX=g++
make -j5
make test
git worktree add --detach ../ruin-04 267560caa9d06cb41ce4748073de7d59d1efa4ea
make -C ../ruin-04 -j5
old=../ruin-04/ruin
mkdir build/probes
python3 bench/verify_frontend.py --old "$old" --compare-binaries
python3 bench/features.py --out build/probes/features.json
python3 bench/streams.py --out build/probes/streams.json
python3 bench/incremental.py --out build/probes/incremental.json
python3 bench/changes.py --old "$old" --repeats 21 --out build/probes/changes.json
python3 bench/lines.py --old "$old" --out build/probes/lines.json
python3 bench/startup.py --old "$old" --out build/probes/startup.json
python3 bench/short.py --old "$old" --out build/probes/short.json
python3 ../ruin-04/bench/measure.py --count 1048577 --repeats 9 --out build/probes/old.json
python3 bench/measure.py --count 1048577 --repeats 9 --baseline build/probes/old.json --out build/probes/new.json
```

Use `--only media`, `--only arenas` or `--only workers` with features.py for individual groups. Repeat incremental.py and changes.py with fresh output paths. For desktop and Rust controls, use the commands and packages in the [native workflow](../.github/workflows/apps.yml) on a private display. The [application guide](../apps/README.md) lists runtime requirements and platform limits.
