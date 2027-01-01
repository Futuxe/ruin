# Ruin 0.1 language and standard library

One UTF-8 file with a `.rj` suffix contains declarations in any order. Exactly one entry point must be `fn main() { ... }`. Write ASCII names matching `[A-Za-z_][A-Za-z_0-9]*`. Names are case-sensitive. Use LF or CRLF, no byte order mark and no NUL bytes. A double slash starts a line comment. Whitespace separates tokens. Statements have a semicolon except after a block.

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

- Arguments are immutable values. A function without a result type can end naturally or use `return;`. A typed function must return a matching value on all paths. The checker conservatively assumes a loop can execute zero times.
- Bind once with `let` and use `var` for reassignment. Both require an initializer. The optional annotation checks its type. Blocks have lexical scope. Redeclaring a visible binding is an error. Separate sibling blocks can reuse names.
- Calls may refer forward. A call returning a value must use that value. A call with no result is a statement. Direct and mutual recursion are rejected. Only the runtime can call main. Functions and agents share one declaration namespace with builtins.
- Keywords are `fn`, `agent`, `state`, `capacity`, `let`, `var`, `buffer`, `if`, `else`, `while`, `return`, `true`, `false`, `u64`, `bool` and `str`.

## Values and evaluation

| Type | Meaning and cost |
| --- | --- |
| `u64` | Unsigned 64-bit value. Decimal literals range from 0 to 18446744073709551615. Leading zeros still mean decimal. Addition, subtraction and multiplication wrap modulo 2⁶⁴. Division truncates and remainder is nonnegative. Zero divisor fails with R102 |
| `bool` | Exactly `true` or `false`. Conditions require bool. Stored using C11 bool |
| `str` | Read-only NUL-terminated bytes. A value copies one pointer to a literal or process argument with process lifetime. Equality compares bytes. String length scans up to the terminator |

String literals use double quotes and support `\n`, `\r`, `\t`, `\"` and `\\`. No implicit conversions, string interpolation, unary minus or string concatenation. A negative mathematical result in unsigned subtraction wraps. Use `if x >= y` to guard an unsigned subtraction when underflow is unwanted.

Expressions evaluate operands and arguments left to right. Parentheses group expressions. Binary operators associate left. From highest precedence to lowest, use calls and indexing, prefix `!`, then the following groups.

| Operators | Inputs | Result |
| --- | --- | --- |
| `*` `/` `%` | u64, u64 | u64 |
| `+` `-` | u64, u64 | u64 |
| `<` `<=` `>` `>=` | u64, u64 | bool |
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

A buffer holds a positive literal number of u64 values. Each execution of its declaration initializes all elements to zero, with linear cost in capacity. The storage requirement is eight bytes per element before optimization and alignment. The index is u64, checked before reading or evaluating the value to store. Element 0 is first. Index at or above the length stops with R101. Whole buffers cannot be copied, returned, passed or sent. A buffer in a handler is local to that invocation.

The compiler limits a function or handler to 4,096 declared buffer elements in total and rejects call chains exceeding 64 functions. It does not estimate whole-program stack use. Scalar locals, C temporaries, nested calls and ABI alignment add space. The parser limits input to 8 MiB, 250,000 tokens, 48 nested control blocks and expression nesting of 64. Split very long expressions into named bindings.

## Builtins

These functions are available without imports. The compiler emits helper code on demand. Calls use buffered C streams. The host may allocate internal I/O buffers. There is no user allocator, collector or background worker.

| Call | Result | Behavior |
| --- | --- | --- |
| `print(x)` | void | Print decimal u64, lowercase bool or string bytes and a newline |
| `write(x)` | void | Same conversion without the newline |
| `read_byte()` | u64 | Blocking read from stdin. Returns 0–255 or 256 at EOF. R109 on a read error |
| `write_byte(b)` | void | Write one u64 as a byte to stdout. R106 if above 255 |
| `argc()` | u64 | Number of program arguments, excluding the executable |
| `arg(i)` | str | Zero-based argument or empty string if missing. Check argc to distinguish an empty argument |
| `parse_u64(s)` | u64 | Linear decimal conversion, nonempty ASCII digits only. R108 on overflow or invalid input |
| `len(s)` | u64 | Length of a string in bytes, excluding its terminator |
| `len(buffer)` | u64 | Constant capacity in elements |
| `assert(test)` | void | Require bool. R105 on false, including optimized builds |

Output functions check reported stream failures and flush stdout at normal exit. R104 indicates a write or flush error. A host signal such as SIGPIPE can terminate the process first. On Windows, using a byte builtin requests binary mode for that stream for the whole program. Text-only output follows native newline conventions. Command-line strings use the host narrow-character encoding.

See [Agents](agents.md) for all six messaging and scheduling operations. See [the CLI](cli.md) for diagnostics, output paths and return codes.
