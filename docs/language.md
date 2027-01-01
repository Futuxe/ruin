# Ruin 0.5 language and standard library

Each UTF-8 file with a `.rj` suffix contains declarations in any order. Exactly one entry point must be `fn main() { ... }`. Write ASCII names matching `[A-Za-z_][A-Za-z_0-9]*`. Names are case-sensitive. Use LF or CRLF, no byte order mark and no NUL bytes. A double slash starts a line comment. Whitespace separates tokens. Statements have a semicolon except after a block.

## Local imports

Put `import "lib/temperature.rj";` at the top of a file, before any declarations. Give check, run or build the entry file. Imports are relative to the importing file. Use forward slashes and keep the resolved files within the entry file's directory tree. A canonical path is loaded once. Imports can share dependencies, and cycles fail at the closing import. All files share one namespace. There are no aliases or implicit downloads. Only the entry file may define main. See [the complete example](../examples/temperatures.rj).

All declarations are checked, including unused ones. Starting from main, the compiler follows function calls and named agent references, including references in conditional code. It omits unreferenced functions, agents and runtime dependencies from generated C. An imported file with an error is identified by its own path. The limit is 256 files, 32 levels including the entry file, and 8 MiB or 250,000 tokens across the whole project.

## Functions and bindings

```rj
fn maximum(a: u64, b: u64) -> u64 {
    if a > b {
        return a;
    } else {
        return b;
    }
}

fn main() {
    let n: u64 = maximum(7, 11);
    var i = 0;
    while i < n {
        write(".");
        i = i + 1;
    }
    print(" done");
}
```

- Scalar and struct arguments are immutable values. Array arguments borrow mutable storage. A function without a result type can end naturally or use `return;`. Every path in a typed function must return a matching value or terminate with fail. The checker conservatively assumes a loop can execute zero times.
- Bind once with `let` and use `var` for reassignment. Both require an initializer. The optional annotation checks its type. Blocks have lexical scope. Redeclaring a visible binding is an error. Separate sibling blocks can reuse names.
- Calls may refer forward. A call returning a value must use that value. A call with no result is a statement. Direct and mutual recursion are rejected. Only the runtime can call main. Structs, functions and agents share one declaration namespace with builtins.
- Keywords are `arena`, `struct`, `list`, `extern`, `import`, `for`, `in`, `break`, `continue`, `bytes`, `i64`, `fn`, `agent`, `state`, `capacity`, `let`, `var`, `buffer`, `if`, `else`, `while`, `return`, `true`, `false`, `u64`, `bool` and `str`.

## Ranges and loops

```rj
fn main() {
    var sum = 0i64;
    for n in -2..5i64 {
        if n == 0i64 {
            continue;
        }
        if n > 3i64 {
            break;
        }
        sum = sum + n;
    }
    print(sum);
}
```

This prints 3. Both bounds have the same integer type. They run once, left to right. The loop variable is immutable and increases by one, excluding the upper bound. An empty or reversed range runs zero times. No sequence is allocated. Break exits the nearest loop. Continue advances a range or rechecks a while condition.

## Values and evaluation

| Type | Meaning and cost |
| --- | --- |
| `u64` | Unsigned 64-bit value. Decimal literals range from 0 to 18446744073709551615. Leading zeros still mean decimal. Addition, subtraction and multiplication wrap modulo 2⁶⁴. Division truncates and remainder is nonnegative. Zero divisor fails with R102 |
| `i64` | Signed 64-bit integer from −9223372036854775808 through 9223372036854775807. Arithmetic and negation are checked. Division truncates toward zero. Remainder follows the dividend sign. Division and remainder by zero fail with R102. Both operations on the minimum value and −1 fail with R110 |
| `bool` | Exactly `true` or `false`. Conditions require bool. Stored using C11 bool |
| `str` | Read-only NUL-terminated bytes. A value copies one pointer to a literal or process argument with process lifetime. Equality compares bytes. String length scans up to the terminator |

Write `42i64` for positive signed values and `-42` or `-42i64` for negative ones. A bare positive literal is always u64, even in a typed binding. Use `to_i64` and `to_u64` for explicit checked conversions. Unary minus accepts i64 expressions. Signed overflow stops with R110 in every build profile. GCC and Clang use checked arithmetic intrinsics. Defining RJ_PORTABLE_MATH when compiling emitted C selects portable range checks.

String literals use double quotes and support `\n`, `\r`, `\t`, `\"` and `\\`. No implicit conversions, string interpolation or string concatenation. A negative mathematical result in unsigned subtraction wraps. Use `if x >= y` to guard an unsigned subtraction when underflow is unwanted.

Expressions evaluate operands and arguments left to right. Parentheses group expressions. Binary operators associate left. From highest precedence to lowest, use calls and indexing, prefix `!` and `-`, then the following groups.

| Operators | Inputs | Result |
| --- | --- | --- |
| `*` `/` `%` | Matching integers | Same type |
| `+` `-` | Matching integers | Same type |
| `<` `<=` `>` `>=` | Matching integers | bool |
| `==` `!=` | Matching scalar types | bool |
| `&&` | bool, bool | bool, skip right if left is false |
| `\|\|` | bool, bool | bool, skip right if left is true |

## Fixed storage

```rj
fn main() {
    buffer samples[16];
    samples[3] = 50;
    print(samples[3]);
    print(len(samples));
}
```

A buffer holds a positive literal number of u64 values. Each execution of its declaration initializes all elements to zero, with linear cost in capacity. The storage requirement is eight bytes per element before optimization and alignment. The index is u64, checked before reading or evaluating the value to store. Element 0 is first. Index at or above the length stops with R101. An array cannot be assigned as a whole value, returned or sent to an agent. A buffer in a handler is local to that invocation.

Use `bytes chunk[16384];` for a zeroed array of 16,384 single bytes. Reading an element produces a u64. Storing a value above 255 fails with R106. `len(chunk)` gives the capacity. Keep the count returned by `read_into` and use only that prefix. Remaining bytes keep their previous values. The [block copy example](../examples/block_copy.rj) handles the final partial block.

The compiler limits a function or handler to 32,768 declared buffer bytes in total and rejects call chains exceeding 64 functions. Use `check --resources` to inspect the conservative buffer bound across calls. This excludes other stack use. Scalar locals, C temporaries, nested calls and ABI alignment add space. The parser limits input to 8 MiB, 250,000 tokens, 48 nested control blocks and expression nesting of 64. Split very long expressions into named bindings.

### Array parameters

```rj
fn build_line(dst: bytes) -> u64 {
    let n = put_str(dst, 0, "Ruin");
    fill_bytes(dst, n, 2, 33);
    return n + 2;
}

fn main() {
    bytes line[16];
    let n = build_line(line);
    copy_bytes(line, n, line, 0, n);
    write_from(line, n * 2);
}
```

This writes `Ruin!!Ruin!!`. Pass a named array to a parameter of type `bytes` or `buffer`. The callee receives a mutable reference and its element count. It can forward that reference and modify elements. The owner retains storage. Two parameters can refer to the same array. Element reads used as arguments are evaluated in source order. The language has no operation to retain the reference beyond the call. For external functions see [the native interface](native.md).

With `--speed`, short innermost unsigned range loops may branch once on the upper bound. When every directly indexed array covers that bound, the compiler removes redundant checks on the immutable index in that branch. Computed indices such as `i + 1` remain checked. The other branch preserves normal checks, including early exits and conditional accesses. This can trade executable size for throughput. See [range lowering](../src/range.cpp).

## Records, lists and parallel_map

See [structured data and CPU work](data.md) for struct syntax, list lifetimes, memory costs, parallel_map and error handling. These operations are built in.

## Builtins

These functions are available without imports. The compiler emits helper code on demand. Calls use buffered C streams. The host may allocate internal I/O buffers. Lists and arenas can request heap storage for Ruin data. Only parallel_map launches computation workers. Native libraries can do both independently.

| Call | Result | Behavior |
| --- | --- | --- |
| `print(x)` | void | Print decimal u64 or i64, lowercase bool or string bytes and a newline |
| `write(x)` | void | Same conversion without the newline |
| `read_byte()` | u64 | Blocking read from stdin. Returns 0–255 or 256 at EOF. R109 on a read error |
| `write_byte(b)` | void | Write one u64 as a byte to stdout. R106 if above 255 |
| `read_into(chunk)` | u64 | Read stdin into a bytes buffer. May block until the buffer fills or EOF. Zero means EOF. R109 on a read error |
| `write_from(chunk, n)` | void | Write exactly the first n bytes to stdout. Requires a u64 count within capacity. R101 if too large, R104 on a short write |
| `put_str(dst, offset, s)` | u64 | Copy string bytes without a terminator. Return the number written. Linear in string length |
| `copy_bytes(dst, offset, src, first, n)` | void | Move n bytes starting at first into dst at offset. Overlap is supported. O(n) |
| `fill_bytes(dst, offset, n, value)` | void | Set n bytes to value in 0–255. O(n) |
| `invert_bytes(data, n)` | void | Invert all bits of the first n bytes in place. Every channel including alpha is affected |
| `lower_ascii(data, n)` | void | Change A–Z to a–z in the first n bytes. Leave other bytes unchanged |
| `mix_pcm16(dst, src, n)` | void | Add signed little-endian 16-bit samples into dst, clamping each sum to −32768…32767. n counts bytes and must be even (R116). Aliasing doubles each sample with saturation |
| `find_byte(data, n, value)` | u64 | First matching offset within the initial n bytes, or n if absent. O(n) worst case |
| `fail("message")` | never returns | Stop with R111, status 4 and the literal message on stderr. No dynamic message values |
| `argc()` | u64 | Number of program arguments, excluding the executable |
| `arg(i)` | str | Zero-based argument or empty string if missing. Check argc to distinguish an empty argument |
| `parse_u64(s)` | u64 | Linear decimal conversion, nonempty ASCII digits only. R108 on overflow or invalid input |
| `parse_i64(s)` | i64 | Optional ASCII minus and one or more decimal digits. R108 on overflow or invalid input |
| `to_i64(n)` | i64 | Convert a u64. R110 if the value exceeds the largest signed integer |
| `to_u64(n)` | u64 | Convert an i64. R110 on a negative value |
| `len(s)` | u64 | Length of a string in bytes, excluding its terminator |
| `len(buffer)` | u64 | Constant capacity in elements |
| `assert(test)` | void | Require bool. R105 on false, including optimized builds |

Bulk byte functions require bytes arrays and u64 offsets, counts and values. Zero-length ranges can start at capacity. Invalid spans trap with R101 before mutation. Byte values above 255 trap with R106.

The three media operations run in linear time with constant scratch space. They operate on raw bytes. Supply decoded pixels or samples yourself. Under `--speed` the emitted C selects SSE2 or little-endian AArch64 NEON when the target advertises support, with a portable tail and fallback. There is no runtime CPU probing. For comparisons, compile the same emitted C with `-DRJ_SCALAR` to disable explicit intrinsics. The C compiler can still vectorize.

On Linux, single-byte I/O uses unlocked C stream operations on the calling thread. Parallel kernels cannot perform I/O. Block I/O uses fread and fwrite. Output functions check reported stream failures and flush stdout at normal exit. R104 indicates a write or flush error. A host signal such as SIGPIPE can terminate the process first. On Windows, using a byte builtin requests binary mode for that stream for the whole program. Text-only output follows native newline conventions. Command-line strings use the host narrow-character encoding.

See [Agents](agents.md) for all six messaging and scheduling operations. See [the CLI](cli.md) for diagnostics, output paths and return codes.
