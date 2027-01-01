# Ruin 0.3 application measurements

## Relay on Linux

The [native app workflow](https://github.com/Futuxe/ruin/actions/runs/53181546290) built the same [Ruin application](../apps/relay/main.rj) and [SQLite backend](../apps/native/sqlite.c) against two different C window adapters. One uses GTK 3.24.41. The second uses X11 and Xft 2.3.6. Both ran on an Intel Xeon 6975P-C shared Ubuntu runner, Linux 7.0.0-1018-aws x86-64, glibc 2.39, GCC 13.3.0, C11, -O3, Ruin 0.3.0 --speed and SQLite 3.45.1.

| Adapter | Median window time | Median peak RSS | Executable bytes |
| --- | ---: | ---: | ---: |
| GTK | 72.50 ms | 80,380 KiB | 32,288 |
| X11 and Xft | 33.28 ms | 8,444 KiB | 32,472 |

[All samples](linux-desktop-03.json) include one interaction run and five subsequent launches per adapter. An [earlier run](linux-desktop.json) on the same CPU model produced similar medians. Reproduce with the [app build and test commands](../apps/README.md#build-and-verification).

The [test](../apps/test_relay.py) creates a temporary database, posts messages in two channels, searches by a mixed-case substring, verifies row counts in the window title, quits and checks database contents. Reopening verifies persistence. Warm launch timing includes process creation, querying the virtual X server with xdotool, focusing the window and observing the expected title. It does not time the first painted pixel. The first run includes database initialization and potentially cold caches. GTK ran first, then the light build, each on a private Xvfb display.

Peak RSS is Linux VmHWM sampled before closing the window. It includes shared mappings in the application process. It excludes the separate X server, compositor and filesystem cache. Both versions blocked while idle. The process CPU counter recorded zero ticks in the median two-second idle window with a 10 ms tick resolution. That measurement cannot establish zero CPU use. No interactive throughput or battery-life claim follows from it.

For this workload the light adapter used about 89% less peak RSS and opened in about 54% less time. It also provides fewer editing and accessibility features. GTK has more complete platform widgets and clipboard support. The executable sizes exclude dynamically linked libraries. The memory difference is primarily a toolkit choice, independent of the language in which the channel logic is written.

## Local media and HTTP

The same run built [Tempo](../apps/player/main.rj), exercised transport controls and verified that two short files decoded in sequence. The [test](../apps/test_player.py) generates silent PCM and uses GStreamer's synchronized fakesink. One paused observation recorded 84,068 KiB peak RSS and no registered process CPU tick in two seconds. The executable was 27,056 bytes. These are smoke observations, with no speed comparison or physical speaker test.

The [HTTP test](../apps/test_fetch.py) checked six loopback cases including an exact 32 KiB payload, overflow, empty body, redirect, error status and refused file URI. No live service or TLS handshake timing was measured.

## Buffered scan against 0.2 and C

[Measured samples](linux-lines.json) compare [Ruin 0.2.0](https://github.com/Futuxe/ruin/tree/ae2ecb7307de65ec8d8504db23954e4e430be74a) with the 0.3 range optimization. Linux 6.18.64 x86-64 on a shared AMD EPYC 9V74, glibc 2.41, GCC 14.2.0, -std=c11 -O3. All programs read the same warm file in 16 KiB blocks. It contains 64 MiB of records of 63 x bytes and a line feed, followed by one extra x byte. All outputs had to report exactly 1,048,576 line feeds.

| Program | Wall ms | CPU ms | Peak KiB | File bytes |
| --- | ---: | ---: | ---: | ---: |
| Ruin 0.2 --speed | 97.53 | 95.75 | 512 | 16,496 |
| Ruin 0.3 --speed | 41.02 | 40.65 | 512 | 16,496 |
| C | 45.89 | 45.17 | 640 | 16,240 |

The [Ruin source](lines.rj) is identical across compiler versions. In 0.3, the compiler can prove the range is covered on one path. That lets GCC vectorize the scan. A checked fallback remains for longer bounds. The [C control](lines.c) relies on fread's count guarantee. Small differences from C on a shared machine are inconclusive. The [native probe](peak.c) measures fork to exit with wait4 CPU time and resident memory, excluding compilation and Python orchestration. These are medians of 15 shuffled launches per program after one warmup, with unstripped file sizes.

```sh
make -j2
git worktree add --detach build/old02 ae2ecb7307de65ec8d8504db23954e4e430be74a
make -j2 -C build/old02
python3 bench/lines.py --old build/old02/ruin --out build/lines-results.json
git worktree remove build/old02
```

These results do not benchmark production messaging or streaming services. See the [earlier compiler comparison](performance.md) for controlled arithmetic workloads in Rust, Blood, C and Ruin.
