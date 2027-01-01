# Calling native libraries

Use an external declaration for operations supplied by a trusted C11 translation unit. Ruin validates calls against the declared types. The build driver supplies matching function prototypes to the C compiler. Each reachable symbol is an ordinary direct call, with no dynamic registry or interpreter.

## First adapter

Save these two files in a private working directory. Use `example.rj` for the Ruin entry.

```text
extern fn uppercase(data: bytes, used: u64) -> bool;

fn main() {
    bytes label[64];
    let n = put_str(label, 0, "Ruin");
    assert(uppercase(label, n));
    write_from(label, n);
}
```

Save the implementation as `case.c`.

```c
#include <stdint.h>
#include <stdbool.h>

bool rj_native_uppercase(uint8_t *data, uint64_t capacity, uint64_t used) {
    if (used > capacity) return false;
    for (uint64_t i = 0; i < used; ++i) {
        if (data[i] >= 'a' && data[i] <= 'z') data[i] -= 'a' - 'A';
    }
    return true;
}
```

```sh
ruin check example.rj
ruin build example.rj --emit-c
ruin run example.rj --native case.c --speed
```

The program writes `RUIN`. The conversion handles ASCII lowercase only. To call a library, include its public header in your adapter and call its functions there. Supply each C file explicitly, for example `ruin build apps/fetch/main.rj --native apps/native/http.c --link curl --speed` with libcurl 7.85+ installed in the compiler's normal search path.

## ABI

| Ruin | C11 representation | Contract |
| --- | --- | --- |
| `u64` | `uint64_t` | Unsigned by value |
| `i64` | `int64_t` | Signed by value |
| `bool` | `bool` from stdbool.h | Boolean by value |
| `str` | `const char *` | Read-only NUL-terminated bytes, input only |
| `bytes` | `uint8_t *, uint64_t` | Borrowed writable storage, then capacity in bytes |
| `buffer` | `uint64_t *, uint64_t` | Borrowed writable storage, then capacity in elements |
| Omitted result | `void` | No returned value |

Each array parameter expands in place to two arguments. Capacity and initialized content length are distinct. Supply explicit counts when only a prefix is meaningful. Results may be u64, i64, bool or void. Return text through a caller-provided bytes array with a count. The compiler rejects string returns from external functions with E331. Use a scalar handle if a library owns an object. Keep pointer management inside the adapter.

Treat the adapter as trusted native code. It can escape language checks. Validate counts and conversions before accessing memory. Pointers may alias. Never retain a borrowed array, hand it to a background worker, free it or alter an input string. Copy content before a library retains it. Keep native callbacks internal to the library adapter and deliver events explicitly on the Ruin thread. Handle initialization, failure and shutdown in the adapter API. Ruin cannot enforce these constraints inside C or account for external allocations, threads and time spent in blocking calls.

## Build behavior

- `--native path.c` adds a C source file, `--include DIR` adds an include directory, `--lib-dir DIR` adds a library directory and `--link NAME` links the named library. Repeat options as needed. Run from a directory where the supplied paths resolve. The driver invokes the compiler with separate arguments.
- The driver injects a temporary header with the reachable signatures using `-include`. Mismatched C definitions fail at compilation. Missing implementations fail at link time. A referenced external without an explicit adapter is a CLI error. Linking against a library directly requires a small wrapper with the expected prefix.
- `check`, `fmt` and `build --emit-c` never execute an adapter or import any C file. The generated C already contains prototypes. Unused external declarations introduce no link dependency. An explicitly supplied C file is always compiled, so specify only the adapters the application needs.
- See the [app examples](../apps/README.md) for a wrapper around pkg-config. Python and pkg-config are build tools for those examples. Applications run with their linked platform libraries.
