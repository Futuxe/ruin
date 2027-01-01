# Ruin 0.2 measurements

## Standalone application cost

[Raw samples](linux-apps.json) from [the application harness](apps.py) compare [0.1.0](https://github.com/Futuxe/ruin/tree/1abe89e7ddaef656a5a8ee5266d3f39409e8c241) with [0.2.0](https://github.com/Futuxe/ruin/tree/209e9f3d1c48328db060589c0fd74efea871553a) on a shared Linux 6.18.64 x86-64 VM with an AMD EPYC 9V74, glibc 2.41 and GCC 14.2.0. Both use C11, the same backend optimizer level in each row, and unstripped executables. The speed comparison feeds 0.1's emitted C to GCC with -O3 because 0.1 lacks a speed flag. The default comparison uses -O2.

Each cell shows the medians for **0.1 → 0.2** over 11 interleaved runs, 55 for startup, after one warmup. The [native probe](peak.c) times fork through process exit, including exec and loader costs. CPU time is child user plus system time reported by wait4. Peak RSS is the child's maximum resident set including shared mappings. File bytes exclude shared libraries, zero-initialized memory and filesystem block rounding. Compilation, Python orchestration and full byte-for-byte output checks are outside the measured interval.

| Program and profile | Wall ms | CPU ms | Peak KiB | File bytes |
| --- | ---: | ---: | ---: | ---: |
| Empty, default | 1.08 → 1.12 | 0.87 → 0.89 | 384 → 384 | 15,832 → 15,832 |
| [16,777,216 queued operations](queued.rj), speed | 87.24 → 78.23 | 87.10 → 78.08 | 512 → 384 | 16,352 → 16,408 |
| [1,048,576 queued readings](sensors.rj), default | 12.49 → 8.79 | 11.88 → 8.10 | 8,704 → 1,536 | 16,368 → 16,384 |
| Same readings, speed | 9.73 → 7.77 | 9.58 → 7.67 | 8,704 → 1,408 | 16,384 → 16,432 |
| [One million decimal lines](decimal.rj), speed | 72.78 → 21.43 | 72.37 → 21.31 | 512 → 384 | 16,280 → 16,336 |
| [16 MiB byte copy](../examples/copy.rj), default | 160.44 → 46.38 | 160.29 → 46.17 | 384 → 384 | 16,368 → 16,392 |
| [16 MiB block copy](../examples/block_copy.rj), default | — → 15.50 | — → 15.08 | — → 640 | — → 16,456 |

The readings test fills the whole mailbox before draining. The compiler proves that all readings fit in a byte, trimming the payload array from 8 MiB to 1 MiB. An unconstrained u64 producer still requires 8 bytes per message. The checked sum is 133693440. The smaller queue test processes 64 full-width messages per batch. A single receiver with only whole-batch drains needs no ring index. Self-sending handlers and partial drains take different paths.

Decimal output writes 999999 down to 0 to a regular file. The speed profile uses a local conversion buffer. Default output on the same program measured 65.08 ms. Block copy uses an explicit 16 KiB buffer and the same input and output as byte copy. Filesystem caches were warm. These results do not predict terminal, disk or network throughput. Some binaries grew slightly. Startup and small RSS differences are close to measurement noise. This host reports RSS at coarse increments.

## Rust, Blood and C on one machine

[Raw samples](linux-cross.json) and [CI run](https://github.com/Futuxe/ruin/actions/runs/53178051746) at [afcdadb](https://github.com/Futuxe/ruin/tree/afcdadbf47e1d67e44f2d8bfc11353f7205fe80b) on GitHub Actions, AMD EPYC 9V74, Linux 7.0.0-1020-azure x86-64, glibc 2.39. Clang 18.1.3 with -std=c11 -O3 for C and all Ruin versions, rustc 1.100.1 with -C opt-level=3 and Blood 0.0.26 with --release and BLOOD_CPU=x86-64. No host-specific CPU flags were requested. The compilers, runtimes and standard library linking policies differ. All files were stripped with the same strip command. The first build observations in the JSON include different setup and caching costs and should not be ranked.

| Executable | Direct ms | Direct KiB | Direct bytes | Reduced ms | Reduced KiB | Reduced bytes |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Ruin 0.1 emitted C | 183.81 | 1,640 | 14,544 | 33.93 | 1,640 | 14,544 |
| Ruin 0.2 ordinary emitted C | 28.17 | 1,640 | 14,544 | 33.91 | 1,640 | 14,544 |
| Ruin 0.2 --speed | 0.62 | 1,384 | 14,544 | 33.94 | 1,384 | 14,544 |
| C | 28.15 | 1,640 | 14,536 | 32.77 | 1,640 | 14,536 |
| Rust | 19.23 | 2,156 | 346,808 | 34.09 | 2,184 | 346,952 |
| Blood | 28.22 | 1,764 | 139,560 | 32.82 | 1,764 | 139,560 |

The [harness](compare/run.py) launches each prebuilt program 21 times in shuffled order after checking small inputs and warming the workload. Wall medians include Python subprocess launch and stdout capture. Each KiB column is median peak RSS over five extra runs using wait4. All four source languages parse the count argument, calculate with wrapping unsigned integers and print one checked decimal result. Every result is checked against an independent Python loop. No host was pinned or dedicated. Do not compare absolute startup figures across harnesses.

- [Direct](compare/direct.rj) performs 134,217,728 logical updates of `x = x * 1664525 + i` starting at 1 and counting down to zero. The checksum is 14371478413602979841. The [speed transformation](../docs/design.md#native-code-optimizations) makes this 28 repeated-squaring rounds. The 0.62 ms figure mostly measures launch and exit. It cannot be used to calculate per-iteration throughput. The ordinary emitted C row isolates the effect of simplifying loop headers and pure expressions with the same backend flags.
- [Reduced](compare/reduced.rj) takes the remainder modulo 1000000007 after each update for 8,388,608 iterations. The checksum is 592924521. This disables the shortcut. Times range from 32.77 to 34.09 ms across implementations. Small differences on a shared runner are inconclusive.

A [separate comparison](linux-comparison.json) on an EPYC 7763, before the speed transformation, measured 209.62 ms for 0.1 and 32.20 ms for 0.2 with Clang -O3. The [generated assembly](https://github.com/Futuxe/ruin/actions/runs/53177312787) showed the simpler loop enabled backend optimization. A [trial Clang unrolling hint](https://github.com/Futuxe/ruin/actions/runs/53079388142) had shown no material improvement and was removed.

## Compiler and I/O improvements

Compare [0.1.0](https://github.com/Futuxe/ruin/tree/1abe89e7ddaef656a5a8ee5266d3f39409e8c241) with [an earlier 0.2.0 revision](https://github.com/Futuxe/ruin/tree/43491f1a0ea27010ab17cde7122d0e6784276d80). Both versions used the same compiler on each host. Measurements are wall-clock medians over 11 interleaved runs after a warmup. The Linux hosts were shared virtual machines.

| Workload | GCC 14.2, 0.1 | GCC 14.2, 0.2 | Clang 18.1.3, 0.1 | Clang 18.1.3, 0.2 |
| --- | ---: | ---: | ---: | ---: |
| Check a file with 3,000 helpers | 31.96 ms | 25.68 ms | 21.13 ms | 19.64 ms |
| Peak check RSS | 11,920 KiB | 10,264 KiB | 13,976 KiB | 12,060 KiB |
| Compile and link that file | 204.46 ms | 82.69 ms | 197.32 ms | 77.49 ms |
| Copy 16 MiB one byte at a time | 160.49 ms | 47.08 ms | 94.92 ms | 48.35 ms |
| Copy 16 MiB with a 16 KiB block | unavailable | 15.81 ms | unavailable | 9.22 ms |

The GCC machine was an AMD EPYC 9V74 running Linux 6.18.64. The Clang machine was an Intel Xeon Platinum 8370C running Linux 7.0.0-1020-azure. Both built Ruin with C++17 and -O2 and programs with C11 and -O2. See [GCC samples](linux-changes.json), [Clang samples](linux-before-hints.json) and the [Clang CI log](https://github.com/Futuxe/ruin/actions/runs/53079091789).

The generated project intentionally calls just one of 3,000 functions. Omitting dead definitions cut the emitted C from 652,076 to 875 bytes. Both executables must print 22. This tests a specific worst case for unused imports. The savings in generated source do not imply the same reduction in executable size. The checker uses smaller syntax nodes, frees temporary input earlier and skips assembling the C program.

The copy test reads and writes regular files using the same repeating 0–255 byte pattern. It validates every output byte outside the timed interval. Linux uses unlocked single-byte operations because Ruin is single-threaded. Block mode makes fewer library calls and needs 16,384 bytes of explicit local storage. The new GCC byte-copy executable grew from 16,368 to 16,392 bytes. Block mode was 16,456 bytes. These gains trade a little code or local memory for throughput.

## Final default profile and agent overhead

The [0.2 default-profile regression run](linux-02-speed.json) used the GCC machine, 16,777,216 iterations, nine workload runs and 45 startup runs. The [method and 0.1 thresholds](README.md) are unchanged.

| Program | Check ms | Build ms | Run ms | Peak KiB | File bytes |
| --- | ---: | ---: | ---: | ---: | ---: |
| Empty | 4.05 | 68.60 | 1.39 | 384 | 15,832 |
| One startup message | 3.31 | 90.91 | 1.30 | 384 | 16,168 |
| Direct | 3.87 | 99.81 | 30.69 | 512 | 16,288 |
| Queued | 3.78 | 115.47 | 90.48 | 512 | 16,352 |

Estimated extra work was 3.56 ns per message in this run. No threshold fired. Machine load changed between releases, and the C controls also ran faster. Use the paired measurements above for release comparisons.

## Reproduction

Build the current checkout and the older compiler in separate directories. These commands assume Linux x86-64, GCC, GNU Make, Python 3.9+ and Git. Choose unused output paths on repeated runs.

```sh
make -j2
git worktree add --detach build/prior 1abe89e7ddaef656a5a8ee5266d3f39409e8c241
make -j2 -C build/prior
python3 bench/apps.py --old build/prior/ruin --out build/apps.json
python3 bench/changes.py --old build/prior/ruin --out build/changes.json
python3 bench/measure.py --out build/ordinary.json
```

For app regressions, repeat the first Python command with a fresh output and `--baseline build/apps.json`. It checks runtime, CPU time, peak RSS and file length against the [same-host thresholds](README.md#regression-policy). CPU uses the wall-time thresholds. A mismatch in host profile or compiler is an error. Re-run any flag and examine the raw samples for noise.

The optional [comparison workflow](../.github/workflows/compare.yml) uses a fresh Ubuntu runner and a pinned Blood release. Run it from GitHub Actions or reproduce on a disposable Linux x86-64 host with Clang, GNU strip, Rust, curl, tar and sha256sum. The following step downloads Blood and verifies the archive against the project's release checksum. No external toolchain download runs during a normal Ruin build or test.

```sh
sh bench/compare/install-blood.sh "$PWD/build/toolchain"
export PATH="$PWD/build/toolchain:$PATH" BLOOD_OFFLINE=1
RUIN_OLD="$PWD/build/prior/ruin" CC=clang python3 bench/compare/run.py
```

Use a temporary directory outside the repository instead of build/prior if you run `make clean` between revisions. Remove the worktree with `git worktree remove build/prior` once finished.
