# Ruin 0.1 design

Ruin is for small native tools and deterministic event processing. Goals are a short edit cycle, bounded storage where possible, clear failure sites and a compiler simple enough to audit. One UTF-8 .rj file is one program. No package resolution, telemetry, runtime daemon, VM or automatic network access.

## Language

```rj
fn double(x: u64) -> u64 {
    return x * 2;
}

agent total(n: u64) capacity 32 {
    state sum: u64 = 0;
    sum = sum + n;
    print(sum);
}

fn main() {
    let count = double(21);
    send(total, count);
    assert(drain(10));
}
```

Braces delimit blocks. Statements end in semicolons. Functions have explicit parameter types and optional result types. Bindings infer a static type, with immutable `let` and mutable `var`. Require boolean conditions and matching operand types. Evaluate left to right with short-circuit logic. Use unsigned 64-bit arithmetic modulo 2^64, checked division and remainder, booleans and immutable NUL-free strings with byte semantics. Fixed local `buffer data[64];` reserves 64 zeroed u64 slots with checked indexing. Include conditionals, loops, byte streams and process arguments.

No user heap, raw pointers, implicit string copies, escaping stack references or garbage collection. Strings refer to literals or process arguments. Reject recursive call cycles and limit local buffers. Large call chains still require adequate host stack. C library buffering and process startup have host-specific costs.

## Agents

Each declaration creates one named, process-local agent with private persistent scalar state and a statically sized typed FIFO. Enqueue copies one value. A bounded ready queue holds one entry per nonempty mailbox. A turn dequeues a message, rotates the agent if more remain, then runs the handler to completion. Sends to a newly ready mailbox append it to the queue. One thread, no locks, no hidden worker. A single mailbox can bypass ready-queue bookkeeping.

Only main can drive the scheduler with `step()` or `drain(limit)`. The latter returns whether all queues are empty after at most limit turns. Handlers and main can send. A full mailbox makes `try_send` return false and `send` fail. Main can inspect pending counts and explicitly discard queued work. Normal exit with pending messages is an error. Runtime failures stop the process and report the source site. No retries, rollback or silent drops. A budget bounds turns, not handler time. An infinite loop or blocking I/O stalls the scheduler. Omit all scheduler code and mailbox data in agent-free programs.

## Blood comparison and scope

The reference here is Anomaly's [Blood README](https://github.com/anomalyco/blood/blob/dev/README.md) and its [official concurrency examples](https://blood-lang.org/). Blood describes scoped tasks, joins, concurrency limits, races and cancellation cleanup. It also documents incremental checks, explicit services and setup guidance for coding agents. Ruin adapts bounded work, visible completion and a short machine-readable check loop. Its named FIFO agents are an independent design. These sources do not establish that Blood implements this mailbox syntax or scheduler. Ruin 0.1 does not implement Blood's parallel task races, incremental compiler, service system or ownership analysis. A small reference and deterministic CLI serve humans and coding agents alike.

## Toolchain

Build the compiler with standard C++17. Lex, parse, resolve names and types, then lower to a single C11 translation unit. Emit only required helpers. Invoke the host GCC or Clang directly without a shell. This reuses mature optimizers and linkers and avoids bundling LLVM. It adds a C compiler dependency at build time, temporary disk traffic and one backend invocation. `check` and `fmt` run without that backend. Output uses the target C library. Support Linux, macOS and Windows (MinGW-w64). Isolate process launch, executable naming and host differences. New ports need a C11 ABI, a C++17 host and tests for the platform adapter.

## Measurement contract

Use hand-written C11 controls with the same compiler, optimizer and I/O. Compare a recurrence directly and through fixed-capacity FIFO dispatch. Check all outputs against an independent oracle. Measure median cold-process check and full compile/link wall time, end-to-end execution, minimal-process launch through exit, peak resident memory per program, exact file bytes and incremental nanoseconds per message. Include both empty and agent startup probes. Record raw samples, CPU, OS, compiler versions, flags, counts and limitations. Use same-host regression thresholds with absolute noise floors, do not mix baselines across machines. Check code exclusion directly in emitted C. Never infer platform-wide speed rankings from these workloads.

## 0.2 design decisions

- A leading `import "lib/math.rj";` resolves relative to the importing file. Canonical files below the entry directory load once into a shared declaration namespace. Reject dependency cycles, duplicate declarations and imported main functions. Report the owning file at check time and runtime. Formatting only reads its input.
- Keep u64 behavior. Add explicit i64 values, negative literals, decimal conversion and arithmetic that stops on overflow. Avoid undefined C operations even at the signed endpoints. No implicit mixing of signed and unsigned operands.
- Lower `for i in 0..n` to an exclusive integer range with bounds evaluated once left to right. Loop bindings are immutable. Break and continue target the innermost loop.
- Compute a conservative bound on declared buffer bytes along a call path, including main during agent dispatch. Expose optional resource reporting and a build-time buffer budget. This is a source-level metric. Stack frames, scalar values, C library calls and compiler optimizations vary by target.
- Keep one native translation unit. Check every declaration even if unreachable. Exclude unused functions and their helper dependencies from emitted C. Compare build cost and output sizes with 0.1 before drawing conclusions.
