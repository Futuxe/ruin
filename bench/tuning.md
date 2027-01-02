# Ruin 0.5.1 measurements

Compare [0.5.0](https://github.com/Futuxe/ruin/commit/f70d4da6dd83919e0fbd2fab6c6fef96e423d643) with 0.5.1 using the same input and host compiler. Measurements ran on shared Linux 6.18.64 x86-64, AMD EPYC 9V74, glibc 2.41 and Debian GCC/G++ 14.2.0. Make built Ruin with C++17 and `-O2`. Times are medians, with warm filesystem caches and unpinned CPUs. Host load varied. Compare interleaved pairs within a run. Use [the final samples](tuning/release.json) for the tables below.

## Standalone programs

[dispatch.py](dispatch.py) compiles matching `--speed` programs (C11 `-O3`) and shuffles their launch order in each of 11 rounds after warm-up. It verifies every output against an independent Python calculation. [peak.c](peak.c) measures launch through exit, user plus system CPU and peak RSS with wait4. Program size excludes shared libraries. Each arrow runs from 0.5.0 to 0.5.1.

| Workload | Wall ms | CPU ms | Peak KiB | Executable bytes |
| --- | ---: | ---: | ---: | ---: |
| 2,048 elements, 1 worker | 0.99 → 0.95 | 0.86 → 0.82 | 384 → 384 | 16640 → 16456 |
| 2,048 elements, 4 requested | 11.47 → 0.86 | 7.72 → 0.78 | 640 → 384 | 16640 → 16456 |
| 2,048 elements, 4 requested with reuse | 6.48 → 0.83 | 6.13 → 0.75 | 640 → 384 | 17472 → 16456 |
| 4,096 elements, 4 requested | 11.69 → 0.99 | 8.27 → 0.84 | 640 → 512 | 16640 → 16456 |
| 4,097 elements, 4 requested | 9.43 → 12.37 | 6.31 → 8.99 | 640 → 640 | 16760 → 16760 |
| 1,048,576 byte messages | 11.07 → 6.48 | 10.03 → 6.08 | 8704 → 1536 | 16592 → 16592 |

### Small maps

Each run initializes elements to their indices, applies `x * 17 + 3` 100 times to every element and checks the wrapping sum. The one-worker control shows how much time scheduling can consume. [The compiler](../src/parallel.cpp) keeps short arithmetic maps on the caller in speed builds. It can omit worker code entirely when the maximum length is known. A larger declared list uses its current length to decide at each call. Every worker expression and limit check still executes. See [the precise rule](../docs/data.md#parallel-processing).

The 4,096 threshold matches a full local u64 buffer. It is conservative and creates a sharp scheduling boundary. The 4,097 case uses a list and still requests threads. Its default binaries matched byte for byte across versions, despite the timing difference. At 65,536 elements even the old one-worker control sometimes beat the pool. Measure on your own hardware when choosing worker counts. [features.py](features.py) also runs a kernel with an inner loop, so the pool still receives real work. That control measured 40.30 ms with fresh threads and 13.71 ms with reuse in 0.5.1.

### Agent storage

A batch consists of 64 reads of 16 KiB, with each byte bound to a local `let` before sending. The handler consumes the full FIFO and computes an order-dependent checksum. Both programs delivered every message. The [range analysis](../src/analysis.cpp) reduced declared payload storage from 8 MiB to 1 MiB. The handler still receives a u64. These static arrays occupy zero-initialized memory, so the reduction shows up in RSS when the queue fills. The executable sizes stayed equal. Direct byte sends were already compact in 0.5.0. Mutable values and unknown producers remain wide. See [storage rules](../docs/agents.md#storage).

## Compiler

[literals.py](literals.py) measures `build --emit-c` through writing to the null device, excluding native compilation and linking. It verifies byte-identical emitted C before timing. Each source contains 2,048 print calls and 293,815 bytes. In 21 interleaved runs, multilingual text took 21.79 → 10.69 ms and the ASCII control took 9.47 → 9.46 ms. The two workloads emit different amounts of C. Compare versions using the same text. [lex.cpp](../src/lex.cpp) now encodes each escaped byte with three octal digits directly.

The [allocation probe](lexer.cpp) links the lexer alone. It counts scalar C++ allocation requests during tokenization of the same 3,000-function source used by [changes.py](changes.py). The 69,014 tokens included 33,009 symbols. Reusing the character sets removed one temporary allocation per symbol with this standard library. Requests fell from 40,690 to 7,681, and cumulative requested bytes fell from 4,852,764 to 4,192,584. These counts exclude parser and backend allocations. They measure allocation traffic, which differs from peak RSS. The full compiler executable grew from 535,528 to 547,984 bytes across the four changes.

## Checks and raw data

Every step ran the complete test suite plus [ordinary and queued probes](measure.py) at 1,048,577 items and three repeats, [a 64 MiB scan](lines.py) with 15 interleaved runs, five runs of [the compiler benchmark](changes.py), and the [feature benchmarks](features.py). Each row links the raw results, including compiler digests and threshold alerts. The two compiler columns refer to the current stage on the 3,000-function workload. They are separate snapshots under different host loads.

| Stage | Tests passed | Check ms | Build ms |
| --- | ---: | ---: | ---: |
| [0.5.0](tuning/baseline.json) | 80 | 29.23 | 102.13 |
| [Map scheduling](tuning/maps.json) | 82 | 17.80 | 76.81 |
| [Mailbox bounds](tuning/mailboxes.json) | 85 | 23.26 | 78.85 |
| [String emission](tuning/strings.json) | 86 | 16.49 | 73.86 |
| [Lexer and final compiler](tuning/release.json) | 87 | 27.07 | 102.00 |

The 21-run compiler follow-up before the lexer change showed a slower build at 68.90 → 74.93 ms. The final paired repeat measured 84.15 → 70.70 ms for a full build and 23.10 → 22.55 ms for checking, with 7,132 → 7,052 KiB peak check RSS. The size of the timing variation makes a general build speed claim unreliable.

The three-repeat screens flagged checks for the minimal and direct programs, plus the minimal agent build. The [interleaved follow-up](short.py) in `release.json` under `alerts` measured 2.52 → 2.55 ms and 2.85 → 2.71 ms for those checks (51 runs), and 62.39 → 61.22 ms for the agent build (21 runs). These were within the existing thresholds. The ordinary minimal build took 49.33 → 56.36 ms in the same follow-up. Both minimal programs had identical binaries across versions.

[Frontend verification](verify_frontend.py) matched formatter output, resource reports and both C profiles for all 25 checked-in programs in the comparison. Dedicated tests cover the changed workloads. [Startup probes](startup.py) found matching C and executable bytes for all four ordinary and agent probes. The full suite also passed with GCC undefined-behavior checks on both the compiler and generated C.

## Reproduce

Use the repository root on Linux with GCC, G++, Make and Python 3.9+. Choose a fresh results directory. To compare with the baseline, build both revisions on the same host. The extra `--reuse-workers` flag applies only to the pool variants. The allocation probe is a standalone diagnostic executable and adds nothing to Ruin builds.

```sh
export CC=cc CXX=g++
make -j5
make test
git worktree add --detach ../ruin-050 f70d4da6dd83919e0fbd2fab6c6fef96e423d643
make -C ../ruin-050 -j5
old=../ruin-050/ruin
mkdir build/timing
python3 bench/dispatch.py --old "$old" --out build/timing/dispatch.json
python3 bench/literals.py --old "$old" --out build/timing/literals.json
g++ -std=c++17 -O2 bench/lexer.cpp ../ruin-050/src/lex.cpp -o build/timing/lexer-old
g++ -std=c++17 -O2 bench/lexer.cpp src/lex.cpp -o build/timing/lexer-new
build/timing/lexer-old
build/timing/lexer-new
python3 bench/verify_frontend.py --old "$old"
python3 bench/changes.py --old "$old" --repeats 21 --out build/timing/compiler.json
python3 bench/short.py --old "$old" --out build/timing/short.json
python3 bench/startup.py --old "$old" --out build/timing/startup.json
python3 bench/measure.py --count 1048577 --repeats 3 --out build/timing/ordinary.json
python3 bench/lines.py --old "$old" --out build/timing/scan.json
python3 bench/features.py --out build/timing/features.json
```

Use [the API guide](../docs/data.md#parallel-processing) to choose a worker count. Rebuild existing applications to use these changes. The test scripts read system compiler versions and CPU details. Temporary paths embedded in diagnostics may change binary hashes between runs.
