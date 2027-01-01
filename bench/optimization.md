# Performance audit of Ruin 0.4

The baseline is [196a80d](https://github.com/Futuxe/ruin/commit/196a80d3e42f1ee1dd7218f32f24810cca1ec1b9). The compiler changes finish at [08b839b](https://github.com/Futuxe/ruin/commit/08b839b8a4dc66194adba9c0b1e11cb161800f43). Both report 0.4.0. Use the commit IDs and compiler hashes in the raw reports to identify builds. There are no new language features, command-line options, dependencies or changes to numeric and error semantics in this audit.

## What was measured

The C++17 driver lexes each file, parses a tree, resolves declarations, type-checks and lowers functions, then checks the call graph. It validates unreachable declarations too. Check mode skips C output and compiler invocation. Native build writes C11, invokes the host compiler and linker, and publishes the executable. Run rebuilds for every invocation. The performance measurements launch built executables directly. Runtime helpers depend on reachable operations. Mailboxes are bounded and cooperative. Only parallel_map requests CPU workers in Ruin code.

Two costs stood out. The original parser retained all token objects until a file's entire tree existed. The checker also created per-function entries for empty storage and call lists. In generated code the speed profile already guarded short ranges once, but accumulated simple byte predicates in a 64-bit counter.

Shared Linux 6.18.64 x86-64, AMD EPYC 9V74, glibc 2.41, Debian GCC and G++ 14.2.0, Python 3.12.16, libcurl 8.14.1. No CPU pinning. Compiler build used Make, C++17 and -O2. Programs used C11 -O2 unless specified. All times are medians, with warm filesystem caches and new processes. Peak RSS is from a small [wait4 launcher](peak.c) and includes process overhead. Binary bytes exclude shared libraries. The compiler RSS figures measure check without the C backend.

## Results by change

Each row links an individual commit and the full raw data, including the slow runs. Check and build are for [3,000 functions](changes.py), only one of which main calls. The compiler still validates all 3,000. The scan columns are paired measurements within the same run of [lines.py](lines.py). The control is the frozen 196a80d compiler in each row. The first two rows compare identical compiler executables. Compare across columns in the same row to limit the effect of host load.

| Revision | Tests passed | Compiler bytes | Check ms | Check KiB | Build ms | Scan control → candidate ms | Samples |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | --- |
| [Baseline](https://github.com/Futuxe/ruin/commit/196a80d3e42f1ee1dd7218f32f24810cca1ec1b9) | 63 | 474480 | 43.12 | 11752 | 108.82 | 34.20 → 35.48 | [JSON](audit/baseline.json) |
| [Portability](https://github.com/Futuxe/ruin/commit/27d80ae35afdf31e3f1837d3cb09b5c50b15fc56) | 64 | 474480 | 41.44 | 11720 | 94.92 | 36.34 → 37.41 | [JSON](audit/portability.json) |
| [Byte counts](https://github.com/Futuxe/ruin/commit/789dd42b7418dcc97e822aa21ba0c714cd95e2c4) | 66 | 478936 | 41.55 | 11736 | 117.52 | 47.01 → 27.47 | [JSON](audit/scan.json) |
| [Token storage](https://github.com/Futuxe/ruin/commit/9b0be7122775311331a263920949a5e382a3a171) | 68 | 487544 | 35.29 | 7996 | 106.76 | 51.72 → 25.34 | [JSON](audit/tokens.json) |
| [Call graph](https://github.com/Futuxe/ruin/commit/08b839b8a4dc66194adba9c0b1e11cb161800f43) | 69 | 482440 | 27.79 | 7956 | 121.57 | 34.65 → 20.49 | [JSON](audit/graph.json) |

1. **Portability.** In `apps/package.py`, use a distinct name for the macOS binary so a case-insensitive filesystem cannot replace it with its own launcher. `tests/test_package.py` exercises three staging layouts. `tests/test_ruin.py` verifies canonical LF bytes via fmt --write, normalizing Windows stdout only in the comparison. The compiler itself was unchanged.
2. **Byte counts.** In `src/range.cpp`, `src/lower.hpp` and `src/compile.cpp`, specialize a single unsigned increment guarded by a byte equality or inequality against a literal in 0 through 255. The speed profile first proves the index range valid. A 16-bit partial is safe because a Ruin byte array has at most 32,768 elements. A static assertion guards this dependency. The final u64 addition preserves wraparound. It still visits every byte. Narrower arithmetic can let the C optimizer process more lanes. An oversized range takes the original checked loop. Side effects, changing predicates, else branches and different increments exclude this optimization. Tests in `tests/test_ruin.py` compare both profiles against Python with randomized packets, maximum-length runs, wraparound, empty and reversed ranges, and identical partial output and error locations on traps.
3. **Token storage.** In `src/ruin.hpp`, `src/lex.cpp`, `src/parser.cpp`, `src/project.cpp`, `src/syntax.hpp`, `src/main.cpp` and `src/format.cpp`, use a deque and release consumed blocks during normal parsing. Lexing still finishes first to preserve error order and token limits. The formatter retains all tokens and comments. The tradeoffs are segmented storage and a larger compiler. New lifetime and invalid-input tests cover long identifiers, imports, comments between a sign and integer, a late lexical error and the token ceiling. In a separate 17-pair comparison against the preceding build, check went from 41.69 to 34.66 ms and 11,836 to 7,988 KiB. Build went from 109.96 to 109.67 ms.
4. **Call graph.** In `src/lower.hpp`, `src/analysis.cpp`, `src/compile.cpp`, `src/builtins.cpp` and `src/parallel.cpp`, record calls, buffers and lists together. Skip empty leaf entries, still count leaf depth and check unreachable cycles. Added tests for 64 and 65 levels, empty and external leaves, separate sibling maxima, and simultaneous main and handler storage. Against the token revision, 17 pairs gave 29.04 → 21.64 ms check, 8,004 → 7,964 KiB and 88.88 → 90.39 ms build.

### Final paired runs

The [final report](audit/graph.json) contains the original paired samples and independent repeats. Each scan uses 15 interleaved runs after warmup. A 64 MiB input of 63 bytes plus a newline per line ends with one extra byte. The executable reads 16 KiB blocks and must print 1,048,576. Ruin uses --speed and the C control uses GCC -O3. All columns include I/O and startup.

| Scan | Baseline wall ms | Final wall ms | Baseline CPU ms | Final CPU ms | C wall ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| First | 34.65 | 20.49 | 34.52 | 20.37 | 38.71 |
| Repeat | 37.96 | 20.22 | 37.80 | 20.08 | 35.78 |

Both Ruin builds measured 16,496 bytes and 512 KiB peak RSS in both runs. The elapsed reduction was 41% and 47%. The input shape and optimizer matter. This comparison does not measure regex search, networking or general application speed.

| Compiler test | Check ms | Peak check KiB | Full build ms |
| --- | ---: | ---: | ---: |
| Baseline → final, 11 pairs | 44.17 → 27.79 | 11732 → 7956 | 111.35 → 121.57 |
| Baseline → final, 25 more pairs | 38.73 → 29.95 | 11736 → 7908 | 117.34 → 102.57 |

Check time fell 37% and 23% on this synthetic workload. Peak RSS fell about 32–33%. Full build timings changed direction, so the data does not establish a general build speedup. The compiler executable increased by 7,960 bytes (1.7%). Workloads with many calls, few tokens or long string literals may behave differently.

### Ordinary code, agents and timing alerts

[measure.py](measure.py) ran the direct and 64-slot FIFO programs with 16,777,216 iterations at -O2, verified against checksum 3335680711842594817. There are nine samples per measurement and 45 for startup. The final values below are from the standard section of the final report.

| Ruin program | Check ms | Build ms | Launch through exit ms | Peak KiB | File bytes |
| --- | ---: | ---: | ---: | ---: | ---: |
| Empty | 3.69 | 67.85 | 1.21 | 384 | 15832 |
| Start with one message | 3.65 | 80.14 | 1.25 | 384 | 16168 |
| Direct | 4.41 | 100.45 | 32.02 | 512 | 16288 |
| Queued | 5.42 | 105.98 | 86.21 | 512 | 16352 |

Queued minus direct was 3.23 ns per message, including batching and dispatch. Matched C times were 32.73 and 89.11 ms. The [paired startup control](audit/startup.json) found identical C and executable hashes across revisions for all four workloads. Over 101 launches, empty startup was 1.155 → 1.261 ms and one-message startup 1.166 → 1.156 ms. No runtime improvement is attributed to these differences.

The standard regression thresholds flagged queued timings even on the portability-only build. The final run flagged the empty build and direct and queued checks. Two additional paired tests ([first](audit/short.json), [repeat](audit/short-repeat.json)) shuffled 51 checks and 21 builds per compiler. Direct and queued check differences changed direction between runs. Empty checks were 2.91 → 3.07 and 3.54 → 3.87 ms. Empty full builds were 66.50 → 75.12 and 64.97 → 68.20 ms. Keep tracking small-command latency. The latter paired differences were below the existing regression thresholds. Identical binaries do not imply identical compilation costs.

The separate [Rust and Blood comparison](scaling.md#special-compiler-transformation-versus-ordinary-execution) includes a shortcut that reduces the number of arithmetic steps. It is excluded from all speed conclusions here.

## Reproduction

Run in a new Linux checkout, with GCC, G++, Make, Python 3, pkg-config and libcurl development files. The archive path below remains fixed as the baseline. Use the revision in each row to rebuild the candidate. Keep runs sequential. Choose a fresh directory for each round.

```sh
mkdir -p build/audit
git archive 196a80d3e42f1ee1dd7218f32f24810cca1ec1b9 | tar -xf - -C build/audit
make -C build/audit -j5
old="$PWD/build/audit/ruin"
make -j5
make test
out=build/report
mkdir "$out"
python3 bench/lines.py --old "$old" --out "$out/scan.json"
python3 bench/changes.py --old "$old" --out "$out/compiler.json"
python3 bench/measure.py --out "$out/standard.json"
python3 bench/scaling.py --out "$out/scale.json"
python3 bench/history.py > "$out/history.json"
python3 apps/build.py fetch && python3 apps/test_fetch.py
python3 apps/build.py batch && python3 apps/build.py batch-check && python3 apps/test_batch.py
python3 bench/verify_frontend.py --old "$old"
python3 bench/short.py --old "$old" --out "$out/short.json"
python3 bench/startup.py --old "$old" --out "$out/startup.json"
```

For the baseline itself run the first five benchmarks inside build/audit with its own compiler as both participants. Its standard benchmark ran first. For the incremental checks use `changes.py --repeats 17` with the previous stage's binary. The final repeat used `--repeats 25` against the original baseline and a second run of lines.py. The new comparison helpers live on the documentation revision. The JSON reports group original samples by script, with the two repeated runs under repeat and scan-repeat and the immediate predecessor under increment. The benchmark program in changes.py generates helper functions and verifies output 22. Its separate stream test verifies a 16 MiB file copy. The scaling and history controls follow [their own methodology](scaling.md). The optional GUI checks run in the native app workflow.

[verify_frontend.py](verify_frontend.py) compares formatter output, resource JSON, default C and speed C for 23 entry points. Only the speed output for lines.rj changed against baseline. Both frontend revisions produced identical output to the byte-count revision for all cases. With the compiler and generated C rebuilt using `-fsanitize=undefined -fno-sanitize-recover=all` and compiler assertions enabled, all 65 compiler and runtime tests also passed.
