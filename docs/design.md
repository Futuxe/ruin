# Ruin design

See the [0.5 design](0.5-design.md) for SIMD, arenas, reusable threads, TCP, accelerated rendering and incremental builds. See the [0.4 design](0.4-design.md) for scoped lists, struct messages and worker threads, and the [application design](apps-design.md) for native integration.

## Original 0.1 scope

Ruin is for small native tools and deterministic event processing. Goals are a short edit cycle, bounded storage where possible, clear failure sites and a compiler simple enough to audit. The first release used one UTF-8 .rj file per program. No package resolution, telemetry, runtime daemon, VM or automatic network access.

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

The original release had no user heap. In 0.4, scoped lists allocate explicitly. The language still excludes raw pointers, implicit string copies, escaping stack references and garbage collection. Strings refer to literals or process arguments. Reject recursive call cycles and limit local buffers. Large call chains still require adequate host stack. C library buffering and process startup have host-specific costs.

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

## Native code optimizations

The frontend keeps effectful expressions and checks in evaluation order. Pure arithmetic can stay inside the generated expression. A simple while condition stays in the C loop header. This exposes induction variables to the backend. For complex tests the compiler emits the necessary statements inside the loop so that continue re-evaluates them. Mailbox analysis and [batch dispatch](agents.md#storage) apply in every profile.

In `--speed` builds, [affine.cpp](../src/affine.cpp) recognizes certain pure unsigned recurrences. It first validates the ordinary loop. The index must be an unsigned range or a countdown to zero with a proven unit decrement. The body must update a single u64 accumulator as `x = a*x + b*i + c` with constant coefficients, besides decrementing the index where applicable. The analysis accounts for whether the decrement precedes the update. It rejects calls, indexed loads, division, modulo, branches, checked signed operations, cross-products of varying values and other effects. It leaves trivial increments and constant assignments for the backend.

For a step that also advances i by d, performing two steps replaces the coefficients by `(a*a, (a+1)*b, (a+1)*c + b*d, 2*d)`. The emitted helper squares the step and applies the powers selected by the bits of the trip count. All operations wrap modulo 2⁶⁴, exactly as in the original loop. This takes at most 64 rounds and constant space. It may add code or cost more for very short loops. Bound expressions still run once in order, even for empty ranges.

The speed profile also emits a small decimal writer when needed. It formats two digits per division in a 22-byte local buffer using a 200-digit lookup table and one checked fwrite. This includes the signed minimum via unsigned negation. Other profiles use the C library's decimal formatter.

## Performance references

Rust's [buffered writer](https://doc.rust-lang.org/std/io/struct.BufWriter.html) illustrates why batching short writes can help. Its [build profiles](https://doc.rust-lang.org/cargo/reference/profiles.html) document optimizer tradeoffs. Ruin gives the caller explicit, bounded byte storage and independent speed and size options. Both preserve checks.

The [Blood benchmark methodology](https://github.com/anomalyco/blood-benchmarks/blob/main/METHODOLOGY.md) emphasizes matching targets, overflow behavior, output validation and reporting noisy measurements. The [Ruin comparison](../bench/performance.md) uses wrapping arithmetic, the same arguments and verified output on one host. Ruin does not require either reference compiler outside that optional benchmark.

### Guarded byte counting

In a speed build, a loop over `bytes` whose only operation is a conditional unsigned increment can count matches in a 16-bit partial and add the result once. The existing range guard must prove the upper bound fits the array. All byte arrays, including borrowed arrays, originate from declarations limited to 32,768 bytes. A static assertion ties the partial width to that limit. The comparison must be equality or inequality against a literal byte, with no alternate action. The original checked loop handles oversized ranges. Every input byte is still inspected. See the [performance audit](../bench/optimization.md) for measured results and cases excluded from the transformation.
