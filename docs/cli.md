# Command-line reference

The interface below is for Ruin 0.5. Supply one entry path with the case-sensitive `.rj` extension. Options follow the subcommand and may appear on either side of the file. Paths starting with a dash need a directory prefix such as `./`.

| Invocation | Behavior |
| --- | --- |
| `ruin --version` or `ruin --help` | Print version or usage to stdout |
| `ruin check FILE.rj [--resources] [--json]` | Check all imports and analyze the call graph. No C program is assembled, compiled or written |
| `ruin build FILE.rj [-o PATH] [--size or --speed] [--force] [--json]` | Compile and link a native binary. Default is the source stem in the current directory. Windows adds .exe |
| `ruin build FILE.rj --emit-c [--speed] [-o PATH] [--force] [--json]` | Emit portable C11 to stdout or the exact output path without invoking CC |
| `ruin run FILE.rj [--size or --speed] [--json] [-- ARGS...]` | Compile in a temporary directory, run once, pass arguments verbatim and remove temporary files on normal return |
| `ruin fmt FILE.rj [--check or --write] [--json]` | Parse only the specified file and print canonical formatting by default. Check for differences or explicitly replace the source. Semantic errors can still be formatted |

Programs that need worker support for [parallel_map](data.md#parallel-processing) also use `-pthread` on POSIX. Speed builds can omit worker support for simple small maps. Include it if compiling their emitted C yourself. Windows builds use the native thread API. Add `--reuse-workers` to `build` or `run` to keep a lazy pool across calls. It also works with `--emit-c`.

The default is `-O2`. Select `--speed` for `-O3` plus [loop and decimal optimizations](design.md#native-code-optimizations) or `--size` for `-Os`. To inspect optimized C without invoking a backend, use `build --speed --emit-c`. The size flag requires a native build. The size profile also removes symbols with `-s` on Linux and Windows or `-Wl,-x` on macOS. All use `-std=c11`. Build uses a temporary sibling directory and publishes only after a successful link. Existing files require `--force`. Publishing without replacement needs hard-link support. The driver rejects .rj output paths, symlink destinations and writes over the input. Use a private, trusted build location. Programs built with `run` need an executable temporary filesystem.

### Optional native integration

Both build and run accept repeated `--native FILE.c`, `--include DIR`, `--lib-dir DIR` and `--link NAME`. Use a bare library name such as `sqlite3`. These flags are incompatible with `--emit-c`. A reachable external requires at least one explicit adapter during native compilation. Check, fmt and C emission never require the adapter or third-party headers. See [the C interface](native.md).

## Incremental builds

Use a private working directory and choose an output that can be replaced. The session waits for an explicit request before its first build.

```sh
printf 'build\nbuild\n' | ./ruin build examples/temperatures.rj --incremental --force -o temperatures --json
```

Write one `build` per line to stdin. Each request yields one flushed JSON record on stdout, even without `--json`. The second successful request above should return the following.

```json
{"status":0,"parsed":0,"reused":2,"backend":false}
```

`status` follows the exit table below. `parsed` and `reused` count files in a completely loaded project. Both stay zero if loading fails. `backend` indicates an attempted C compiler launch. Diagnostics stay on stderr, in JSON with `--json`. Consume both pipes when integrating an editor. A failure keeps the last published output and accepts another request. EOF releases the cache and exits with the last status, or zero for an empty session.

The compiler reads all source bytes, resolves imports and verifies limits, types and reachability each time. It reuses syntax trees at the same file index with identical bytes. Only identical generated C and threading requirements under fixed options permit reusing the last linked program. Publication always uses a separate copy. A changed diagnostic location can trigger a real link.

The cost is one prior project in memory, its source text, the last linked C source and an extra temporary executable beside the output. Changed modules can briefly coexist with the previous version. Use `--force` explicitly. `--emit-c`, `--native`, `--include`, `--lib-dir` and `--link` are unsupported in a session. Restart after toolchain, header or library changes. Ordinary invocations retain no session state.

## Inspect or limit storage

```sh
ruin check examples/temperatures.rj --resources
ruin build examples/block_copy.rj --max-buffer-bytes 16384 --speed
```

The check prints a single JSON record to stdout on success.

```json
{"files":2,"declarations":3,"reachable":3,"agents":1,"message_slots":5,"payload_bytes":40,"buffer_bytes":0}
```

The report counts files, declarations, reachable declarations including agents, referenced agents and reserved message slots. The `payload_bytes` field estimates [mailbox array storage](agents.md#storage) at the host pointer width, excluding counters, alignment and state. The `buffer_bytes` field sums declared local storage within each function and takes the largest sum on any reachable chain of calls. While an agent is running, main's own buffers are counted too. Sibling calls use the larger bound. Mutually exclusive local buffers count together. Unused functions are checked but excluded from this total.

Set `--max-buffer-bytes N` on check, build or run to reject a higher bound with E330 before invoking the backend. The limit includes u64 and byte buffers. It excludes mailbox payloads, private state, scalar locals, ABI costs, runtime helpers, external functions and library storage. Passing an array does not add its contents to the bound a second time. This cannot guarantee that the host stack or total RAM is sufficient.

When a reachable function declares a list or arena, the resource report adds `list_bytes`. The bound uses the same call-path rules for ordinary list capacities and arena sizes, even where branches are mutually exclusive. It counts ordinary element storage using the host ABI and each arena once, including unused space. The limit always budgets eight bytes per `u64` slot, even when [speed builds narrow private storage](data.md#scoped-lists). Arena-backed lists use the region's budget. Alignment and available space are checked at runtime. It excludes allocator metadata, temporary old storage during reallocation, list headers and OS thread stacks. The field is absent for zero. Set `--max-list-bytes N` on check, build or run to reject a higher bound with E337. Set it to 0 to disallow reachable lists and arenas. Native allocations remain outside both limits.

## Errors and automation

| Exit | Meaning |
| --- | --- |
| 0 | Success |
| 1 | Invalid program or formatting differs with `fmt --check` |
| 2 | Invalid command, flags, source extension or output conflict |
| 3 | Host I/O, launch or backend failure |
| 4 | Generated program reported a runtime error |

On Unix an external signal terminating a child can also produce 128 plus its signal number. Forced termination and operating system messages are outside Ruin's diagnostic protocol.

Diagnostics go to stderr. `--json` emits one JSON object per diagnostic on a single line. Success emits no diagnostic. Program stdout, formatted source and emitted C stay on stdout. A binary built with `--json` also uses JSON for its own runtime errors. Source paths are embedded as supplied when error sites are emitted. Prefer relative paths in distributed builds.

For a file `bad.rj` containing `fn main(){print(1/0);}`, running `ruin run bad.rj --json` reports the slash.

```json
{"severity":"error","file":"bad.rj","line":1,"column":18,"code":"R102","message":"division by zero"}
```

Locations are one-based lines and UTF-8 byte columns. Tabs count as one byte. Driver errors without a specific token use 1,1. The compiler stops at the first error. E0xx identifies CLI or tool failures, E1xx lexical errors, E2xx syntax, E3xx semantic checks, E400 formatting differences and R1xx runtime failures. E002 includes captured C compiler diagnostics.

## Editing loop

```sh
ruin fmt --write examples/gcd.rj
ruin check examples/gcd.rj --json
ruin run examples/gcd.rj -- 48 36
ruin build examples/gcd.rj --emit-c -o gcd.c
```

In automation, read the status first, then parse stderr for failing checks. Use `fmt --check` to keep CI read-only. Running a program executes native code with the caller's permissions. Checking or formatting never executes the source.
