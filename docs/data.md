# Structured data and CPU work

## Structs

```rj
struct Track {
    title: str, seconds: u64
}

fn shorter(a: Track, b: Track) -> Track {
    if a.seconds < b.seconds {
        return a;
    }
    return b;
}

fn main() {
    let a = Track("North", 180);
    let b = Track("South", 240);
    print(shorter(a, b).title);
}
```

A struct has a distinct type identified by its declaration name. Define 1 to 64 uniquely named fields with types u64, i64, bool or str. Construct with all fields in declaration order. Arguments are evaluated left to right. Read fields with a dot. To update a mutable value, assign a new complete value. Print and compare individual fields. There is no implicit field equality or string conversion.

Ruin can copy a struct through function parameters, return values, list elements and [agent messages](agents.md). Field values live inline, including immutable string pointers. Copying a record can copy all its fields and native padding. Nested structs, array fields, list fields, record-valued agent state and structs at the native ABI are unsupported. Pass individual fields to native code.

## Scoped lists

```rj
fn main() {
    list durations: u64 capacity 5000;
    if !try_reserve(durations, 2) {
        fail("No room for tracks.");
    }
    push(durations, 180);
    push(durations, 240);
    durations[1] = durations[1] + 1;
    print(durations[1]);
    clear(durations);
    assert(len(durations) == 0);
}
```

Each ordinary list owns contiguous storage for scalar or struct values. Supply a positive literal maximum. A declaration starts with length and reserved space zero. It has a pointer and two 64-bit counters, usually 24 bytes before optimization. No element allocation happens until requested. A growth starts at four slots or the smaller declared limit. Later growth doubles the reserved capacity up to the limit. A larger reservation can skip growth steps. Overflow is checked before allocation. Reserve once for a known batch to reduce reallocations and copies.

| Operation | Return and cost |
| --- | --- |
| `len(xs)` | Current length in elements as u64, constant time |
| `reserved(xs)` | Current allocated slots as u64, constant time |
| `try_reserve(xs, n)` | True if space for at least n total elements is available, preserving length. False on failure |
| `push(xs, value)` | Append one value. R112 on capacity or allocation failure |
| `try_push(xs, value)` | True on successful append. False on growth failure. The value expression is still evaluated |
| `xs[i]`, `xs[i] = value;` | Load or replace one element by u64 index. R101 if i reaches the current length. Index validation precedes the right hand side |
| `drop_last(xs)` | Remove the last element, retaining storage. R101 if empty |
| `clear(xs)` | Set length to zero, retaining storage. Does not erase the old bytes |

Growth may move all elements and briefly require both allocations. On failure existing data and capacity survive. Push is amortized constant time for a fixed element type. Indexing and shrinking have constant bookkeeping cost. An element load copies the value. No reference into a list can escape. A list itself cannot be copied, passed to another function, returned or sent to an agent. The declaring block releases storage on normal exit, return, break or continue. A runtime trap terminates the process.

With `--speed`, an ordinary `u64` list can store elements in 1, 2 or 4 bytes if every `push`, `try_push` and indexed assignment has a sufficiently small upper bound. Reads widen back to `u64`. A later write on any branch can widen the whole list. The compiler tracks literals, immutable aliases, range indices, bounded lengths, byte loads and remainder by a positive literal. It treats mutable or unknown values conservatively. A list used by `parallel_map` always has 8-byte elements. Arena layouts, growth in slots, error checks and evaluation order are unchanged. Lower byte requests may succeed where a larger allocation would fail.

Use [resource reporting](cli.md#inspect-or-limit-storage) and `--max-list-bytes` to enforce a source-level ceiling. For small fixed scratch storage use a buffer or byte array. A program with no reachable lists emits no list allocator. See [playlist.rj](../examples/playlist.rj) for a list of records.

## Scoped arenas

```rj
fn main() {
    arena scratch[1024];
    for i in 0..3 {
        list samples: u64 capacity 128 in scratch;
        push(samples, i);
        print(samples[0]);
    }
}
```

An arena requests a positive literal number of bytes from the heap once when its declaration executes. Each list declared `in scratch` takes an aligned slice for its entire capacity immediately. Length starts at zero and `reserved` equals capacity. `try_reserve` succeeds up to that capacity without allocating. `try_push` returns false on a full list and `push` traps with R112. A failed allocation or insufficient space, including alignment padding, traps with R115 at the declaration. No fallback allocation occurs.

A list releases its slice in reverse declaration order when its block exits, including `return`, `break` and `continue`. `clear` leaves the slice reserved. The region is freed at the end of its own block. The language permits no reads of uninitialized or released elements. Arena names can only select local list storage. Choose an ordinary list for sparse use and an arena for repeated bounded work. See the [batch example](../examples/arena.rj).

## Parallel processing

```rj
fn square(x: u64) -> u64 {
    return x * x;
}

fn main() {
    buffer samples[4];
    samples[0] = 3;
    samples[3] = 7;
    parallel_map(samples, 2, square);
    print(samples[0] + samples[3]);
}
```

`parallel_map(data, workers, kernel);` replaces every u64 value in an entire buffer or the initialized prefix of a u64 list. Data can also be a borrowed buffer. The operation returns after all work completes. Each invocation observes one independent input and produces one result at the same index. No input-sized copy or intermediate list is needed.

- The worker argument is a u64 limit in 1 through 32 including the caller. Other values stop with R113. The implementation uses at most one worker per element. A single worker, empty data or one element starts no new threads.
- Supply a local function taking and returning one u64. It may use local variables, unsigned and boolean operations, nonzero literal divisors, branches and for loops. Calls, input, output, allocations, while loops and signed operations are excluded. E338 flags a signature mismatch. E339 identifies a disallowed operation. The restrictions prevent worker access to agents or native code.
- In `--speed` builds the caller handles up to 4,096 elements when the kernel is a single return of a literal, parameter or expression with at most two levels of unsigned `+`, `-` and `*`. This avoids launching or waking workers for short arithmetic loops. The compiler checks the worker expression once, even for empty data. Larger lists use their current length at each call. If all reachable maps qualify statically or specify one literal worker, speed builds omit the thread runtime, even with `--reuse-workers`. Default and size builds retain the original dispatch policy.
- For parallel calls the implementation partitions contiguous ranges, starts POSIX or Windows threads, handles the remainder on the caller and joins. Thread creation failure leaves more work for the caller. Join failure terminates with R114. By default each call creates fresh workers. OS stack reservations, scheduling and joining cost time and memory. A handler calling parallel_map blocks other agents until completion.
- With `--reuse-workers` the calling thread still participates and waits for completion. Up to 31 extra threads start on demand, wait on condition variables between maps and join at normal program exit. Later small calls retain the high-water thread count and OS stack reservations. Programs with no reachable map omit this support.
- Choose one worker for small inputs. Measure several counts on representative data. More workers can increase CPU time and peak memory even when elapsed time decreases. The [benchmark](../bench/map.rj) has a million independent inputs.
