# Command-line reference

The interface below is for Ruin 0.1. Supply one source path with the case-sensitive `.rj` extension. Options follow the subcommand and may appear on either side of the file. Paths starting with a dash need a directory prefix such as `./`.

| Invocation | Behavior |
| --- | --- |
| `ruin --version` or `ruin --help` | Print version or usage to stdout |
| `ruin check FILE.rj [--json]` | Parse, type check and lower in memory. No C invocation or output files |
| `ruin build FILE.rj [-o PATH] [--size] [--force] [--json]` | Compile and link a native binary. Default is the source stem in the current directory. Windows adds .exe |
| `ruin build FILE.rj --emit-c [-o PATH] [--force] [--json]` | Emit portable C11 to stdout or the exact output path without invoking CC |
| `ruin run FILE.rj [--size] [--json] [-- ARGS...]` | Compile in a temporary directory, run once, pass arguments verbatim and remove temporary files on normal return |
| `ruin fmt FILE.rj [--check or --write] [--json]` | Parse syntax and print canonical formatting by default. Check for differences or explicitly replace the source. Semantic errors can still be formatted |

`--size` selects `-Os` instead of `-O2`. It also removes symbols with `-s` on Linux and Windows or `-Wl,-x` on macOS. Both use `-std=c11`. Build uses a temporary sibling directory and publishes only after a successful link. Existing files require `--force`. Publishing without replacement needs hard-link support. The driver rejects .rj output paths, symlink destinations and writes over the input. Use a private, trusted build location. Programs built with `run` need an executable temporary filesystem.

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
