# Cooperative agents

Use agents when named state and explicit delivery order make a pipeline easier to reason about. For independent arithmetic, an ordinary loop avoids enqueue and dispatch work. A program with no reachable agent emits no agent queues or scheduling functions. Only explicit [parallel_map](data.md#parallel-processing) calls can start Ruin computation workers.

```rj
agent countdown(n: u64) capacity 1 {
    state turns = 0;
    turns = turns + 1;
    print(n);
    if n > 1 {
        send(countdown, n - 1);
    }
}

fn main() {
    send(countdown, 3);
    if !drain(2) {
        print("one turn left");
        assert(step());
    }
    assert(pending(countdown) == 0);
}
```

This prints 3, 2, the message and 1 on separate lines. Each reachable agent declaration names a single static mailbox and a handler with one immutable scalar or struct message parameter. Place any `state name: type = literal;` declarations first. The type can be inferred. Each state value is private, mutable and initialized once. Regular bindings and local buffers start fresh per turn. Messages copy a u64, i64, bool, immutable string pointer or flat struct. Lists and arrays cannot be sent. State initializers remain scalar literals. No agent handles escape at runtime. Targets are resolved by name at compile time.

## API and costs

| Call | Allowed in | Result and cost |
| --- | --- | --- |
| `send(agent, value)` | main or handler | Enqueue in O(1). R107 when full |
| `try_send(agent, value)` | main or handler | O(1) bool. False leaves a full mailbox unchanged. The value expression is still evaluated |
| `pending(agent)` | main | O(1) u64 count for this mailbox |
| `step()` | main | False when idle. Otherwise dispatch exactly one turn and return true. O(1) scheduling plus handler work |
| `drain(limit)` | main | Run at most this many turns across all agents. True if idle afterward. Zero checks readiness only. Cost is proportional to turns plus handler work |
| `discard(agent)` | main | Explicitly drop queued messages, preserving private state. O(number of agents) worst case to compact the ready queue |

Ordinary functions cannot use the scheduling or messaging API. They can still be called from a handler for computation or I/O.

## Order and failure

1. A send to an empty mailbox adds its agent to the end of the ready queue. Further sends append to its FIFO without adding duplicate ready entries.
2. A step takes the first ready agent and pops its oldest message. If there is a backlog, the agent goes to the back of the ready queue before its handler starts.
3. The handler runs synchronously. Its sends follow the same rule, including sends to itself. Popping first lets a capacity-one agent schedule its own next turn.
4. An early handler return ends only that turn. A return from main checks for outstanding messages and fails with R103 if any remain. Call drain or discard explicitly.

A handler that blocks or loops forever stops all delivery. A turn budget cannot preempt it. There are no concurrent writes, retries, restarts or rollback. Assertions, bounds errors, queue overflow and other runtime traps stop the process with status 4. Previous output or other effects may already be visible. Use try_send, finite drain limits and a deliberate response to backpressure when accepting unpredictable input.

## Storage

Total mailbox capacity is limited to 1,048,576 slots across referenced agents. Every individual capacity also has this limit. An unreferenced agent emits no mailbox or handler. A referenced mailbox stores an unsigned count, an optional ring index, and its payload array. State uses static storage as well. Multiple agents share a circular ready queue containing one unsigned index per agent and two counters. Queue operations allocate no heap storage. A handler can explicitly use lists or parallel_map. The scheduler waits for the entire handler before the next turn.

`ruin check FILE.rj --resources` includes the total payload array size in `payload_bytes`. For a [record message](../examples/playlist.rj), each slot includes estimated field and tail padding under the native ABI. Counters, padding outside the array and state are separate. If the handler never reads its argument, the compiler only counts messages. Enqueue still evaluates the argument and applies the capacity check.

For u64 messages the compiler inspects all reachable sends, including `try_send` and sends in handlers. It recognizes unsigned literals, byte elements, `read_byte()` including EOF, and remainders with a literal divisor. The compiler follows these bounds through immutable `let` bindings and unsigned range indices with a bounded exclusive end. Local array lengths, list capacities and `read_into` results also provide upper bounds. Mutable values, arbitrary function results and wrapping arithmetic keep the full width unless a later operation proves a smaller bound. Each slot takes the smallest safe width of 1, 2, 4 or 8 bytes. Any unbounded producer forces 8 bytes. A [batch of 1,048,576 readings](../bench/sensors.rj) taken modulo 256 needs 1 MiB for payloads. The handler still receives a u64. Signed integers use 8 bytes. A boolean uses one byte on tested targets and a string uses one pointer.

A sole handler that cannot send cannot observe the queue changing during dispatch. The compiler drains contiguous spans in order. With no `step()` and only literal budgets at least as large as capacity, each batch starts at index zero and the ring head is omitted. Partial drains retain pending messages. Self-sends and multiple handlers use turn-by-turn dispatch.

Run `ruin build examples/agents.rj --emit-c` to inspect the two-stage [example](../examples/agents.rj). Compare it with `ruin build examples/hello.rj --emit-c`.
