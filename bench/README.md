# Reproducing Ruin measurements

See [Relay rendering](relay.md) for paired X11 and SDL measurements, saved draft checks and frame comparisons.

See the [0.5.1 measurements](tuning.md) for small maps, agent memory, lexer allocations and multilingual source code.

See the [0.5 report](features.md) for SIMD, allocation, thread reuse, TCP overlap, renderer costs and incremental builds.

See the [0.4 performance audit](optimization.md) for before-and-after builds, test counts, repeat samples and regression alerts. The [application results](scaling.md) cover parallel map, HTTP, SQLite, Rust and Blood.

For 0.3, start with the [desktop and scan benchmarks](desktop.md). See [Ruin 0.2 performance](performance.md) for updated measurements, Rust and Blood controls and the paired release comparison. The tables below preserve the original 0.1 baseline.

From the repository root, build once with `make -j2`. Python 3.9+ uses only its standard library. CC identifies the compiler used for Ruin and C. Run on a quiet machine with the same compiler, OS and power settings for both revisions.

```sh
python3 bench/measure.py --out build/baseline.json
python3 bench/measure.py --size --out build/small.json
# Rebuild after a change, keeping the baseline.
python3 bench/measure.py --baseline build/baseline.json --out build/after.json
```

Choose new output paths for each run. A quick correctness check uses `--count 65537 --repeats 1`. Its sample count is too small for speed conclusions. CI uses that workload to exercise a partially filled batch.

## Workloads

Each .rj program has a handwritten C11 control with the same name. Both use the same host compiler and flags. The C versions return status 4 for relevant errors. Ruin also carries diagnostic text and source sites, which costs space.

- **start** enters and exits an empty program.
- **start_agent** sends the argument count to a capacity-one mailbox, processes one turn, checks for zero and exits. Optimizers may remove redundant storage. This measures a minimal useful path.
- **direct** parses the count from argv, starts with 1 and iterates `sum = sum * 1664525 + n` modulo 2⁶⁴ for n from count minus one down to zero. It prints one decimal checksum.
- **queued** computes the same recurrence through one 64-slot FIFO and persistent handler state, draining at multiples of 64. The C control implements a checked ring with the same drain limit. Both languages' checksums must match a Python integer oracle for every run.

The harness first builds and runs each case once. Timed runs use fresh processes and warm filesystem caches. Order is shuffled using a fixed seed. Wall time runs from just before subprocess launch until exit and stdout/stderr capture. Build includes the frontend where applicable, the C compiler, link and output publication. Check runs the Ruin frontend alone. Executable size is the exact file length before any packaging. Shared libraries and zero-initialized memory are outside that file length.

Startup is measured through process exit, including launcher costs. Runtime covers the complete workload, including startup. Extra time per message is (queued median − direct median) / count. This includes batching, checks and dispatch. It does not isolate a single send instruction or model parallel scaling.

Peak resident set size comes from a separate launch via [peak.c](peak.c) and `wait4` on Linux and macOS. A small native parent limits inherited RSS. Figures are KiB as reported by the host, include process overhead and can have a substantial floor or coarse resolution. Matching readings do not imply identical allocations. Windows currently omits this metric.

## Recorded Linux run

Ruin 0.1.0 built with g++ 14.2.0, C++17 and -O2. Shared virtualized Linux 6.18.64 x86-64, glibc 2.41, AMD EPYC 9V74, Python 3.12.16 and Debian GCC 14.2.0 as cc. No CPU pinning. 16,777,216 iterations, checksum 3335680711842594817. Medians use nine samples per timed or memory metric, with 45 for startup time. Raw samples are in [linux-speed.json](linux-speed.json) and [linux-size.json](linux-size.json).

### Default builds with -std=c11 -O2

| Program | Check ms | Build ms | Run ms | Peak KiB | Bytes |
| --- | ---: | ---: | ---: | ---: | ---: |
| Ruin start | 5.56 | 102.86 | 2.21 | 384 | 15,832 |
| C start | — | 89.18 | 2.41 | 384 | 15,832 |
| Ruin start_agent | 8.54 | 129.54 | 2.42 | 384 | 16,152 |
| C start_agent | — | 134.39 | 2.16 | 384 | 15,856 |
| Ruin direct | 4.15 | 173.19 | 59.37 | 512 | 16,272 |
| C direct | — | 134.63 | 46.02 | 512 | 16,136 |
| Ruin queued | 8.55 | 173.82 | 166.69 | 512 | 16,344 |
| C queued | — | 134.78 | 149.73 | 512 | 16,216 |

The estimated extra cost was 6.40 ns per message in Ruin and 6.18 ns in C. The Ruin queue added 72 file bytes over its direct program. The mailbox itself has 512 bytes of message storage plus counters and padding in zero-initialized data. Runtime varied considerably, from 81.8 to 299.9 ms for the Ruin queue alone. Small differences between implementations here are inconclusive.

### Size builds with -std=c11 -Os -s

| Program | Check ms | Build ms | Run ms | Peak KiB | Bytes |
| --- | ---: | ---: | ---: | ---: | ---: |
| Ruin start | 6.48 | 121.22 | 1.36 | 384 | 14,384 |
| C start | — | 72.02 | 1.48 | 384 | 14,384 |
| Ruin start_agent | 6.82 | 115.65 | 1.28 | 384 | 14,480 |
| C start_agent | — | 93.00 | 1.51 | 384 | 14,384 |
| Ruin direct | 5.56 | 121.97 | 52.05 | 512 | 14,496 |
| C direct | — | 97.89 | 44.90 | 512 | 14,496 |
| Ruin queued | 5.95 | 152.12 | 142.23 | 512 | 14,504 |
| C queued | — | 159.45 | 132.98 | 512 | 14,496 |

The smaller Ruin queue executable saved 1,840 bytes by optimizing for size and stripping symbols. Estimated extra time per message was 5.38 ns in Ruin and 5.25 ns in C. The check command is identical across profiles. Its variation illustrates measurement noise. No speed ranking across flags, languages or operating systems follows from this sample.

## Regression policy

`--baseline` checks profile compatibility and exits 1 if a Ruin median increases by more than **both** thresholds in a row. A mismatched profile raises an error. Re-run a flagged workload before attributing a change to the compiler. Compare the C control for signs of load drift. The checked-in samples document one system. Capture a local baseline for other hosts.

| Metric | Relative | Absolute |
| --- | ---: | ---: |
| Check | 30% | 0.5 ms |
| Build | 25% | 5 ms |
| Run or startup | 20% | 0.3 ms |
| Peak RSS | 15% | 128 KiB |
| File length | 3% | 128 bytes |
| Extra time per message | 30% | 0.5 ns |
