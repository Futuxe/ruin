#include "lower.hpp"

namespace rj {
namespace {
// A map over at most one local buffer of cheap arithmetic can cost more to
// schedule than to execute. Keep the rule independent of host timing and CPU
// count. A single return with at most two levels excludes loops and division.
constexpr uint64_t inline_items = 4096;
static_assert(max_local_buffer_bytes / sizeof(uint64_t) <= inline_items);

bool cheap_expression(const Node &n, unsigned depth) {
    if (n.op == Op::value) return true;
    if (!depth || n.op != Op::binary ||
        (n.tok.text != "+" && n.tok.text != "-" && n.tok.text != "*")) return false;
    return cheap_expression(n.args[0], depth - 1) && cheap_expression(n.args[1], depth - 1);
}

bool cheap_kernel(const Decl &d) {
    return d.body.size() == 1 && d.body[0].op == Op::result &&
           d.body[0].args.size() == 1 && cheap_expression(d.body[0].args[0], 2);
}

// Kernels are also checked normally as functions. This whitelist additionally
// excludes shared state, foreign calls, runtime traps and unbounded loops.
void validate_kernel(const vector<Node> &block) {
    for (const auto &n : block) {
        bool ok = false;
        switch (n.op) {
        case Op::value:
            ok = n.tok.kind == Kind::number || n.tok.kind == Kind::word;
            break;
        case Op::unary: ok = n.tok.text == "!"; break;
        case Op::binary:
            ok = (n.tok.text != "/" && n.tok.text != "%") ||
                 (n.args[1].tok.kind == Kind::number && number(n.args[1].tok) != 0);
            break;
        case Op::bind: case Op::assign: case Op::result: case Op::branch:
        case Op::range: case Op::control: ok = true; break;
        default: break;
        }
        if (!ok) fail(n.tok.at, "E339", "parallel kernels allow only local unsigned and boolean operations, nonzero literal divisors, branches and for loops");
        validate_kernel(n.args);
        if (n.blocks) {
            validate_kernel(n.blocks->body);
            validate_kernel(n.blocks->other);
        }
    }
}
}

Value Lower::parallel_map(const Node &n) {
    if (n.args.size() != 3) fail(n.tok.at, "E320", "parallel_map expects data, workers and a function name");
    const auto &data = n.args[0];
    if (data.op != Op::value || data.tok.kind != Kind::word)
        fail(data.tok.at, "E326", "pass the name of a buffer or u64 list");
    auto b = lookup(data.tok);
    if (b.value.type != Type::buffer && !(b.value.type == Type::sequence && b.item == Type::number))
        fail(data.tok.at, "E326", "parallel_map requires a buffer or u64 list");
    // Map kernels write arbitrary u64 values through a uint64_t pointer.
    if (b.storage) list_bounds[b.storage - 1] = UINT64_MAX;
    auto workers = temp(Type::number, expect(n.args[1], Type::number)).code;
    auto &fn = n.args[2];
    auto &name = fn.tok.text;
    auto it = names.find(name);
    if (fn.op != Op::value || it == names.end() || it->second->external ||
        it->second->params.size() != 1 || it->second->params[0].type != Type::number ||
        it->second->result != Type::number)
        fail(fn.tok.at, "E338", "expected a local fn kernel(x: u64) -> u64");
    if (validated.insert(name).second) validate_kernel(it->second->body);
    usage[current->name.text].calls.push_back(fn.tok);
    if (!emitting) return {Type::unit, ""};
    line("if (" + workers + " < 1 || " + workers + " > 32) " +
         trap(n.args[1].tok, "R113", "parallel_map workers must be in 1..32"));
    // A worker expression can have effects and must still run once, even
    // when the map is empty or no threads will be emitted.
    bool cheap = speed && cheap_kernel(*it->second);
    bool one = n.args[1].tok.kind == Kind::number && number(n.args[1].tok) == 1;
    if ((speed && one) || (cheap && (b.value.type == Type::buffer || b.max_count <= inline_items))) {
        string item = b.data() + "[rj_i]";
        line("for (uint64_t rj_i = 0; rj_i < " + b.count + "; ++rj_i)");
        line("    " + item + " = f_" + name + "(" + item + ");");
        return {Type::unit, ""};
    }
    kernels.insert(name);
    string requested = "(unsigned)" + workers;
    if (cheap) requested = b.count + " <= " + to_string(inline_items) + " ? 1u : " + requested;
    line("rj_map(" + b.data() + ", " + b.count + ", " + requested + ", map_" + name +
         ", " + site(n.tok) + ");");
    return {Type::unit, ""};
}

string Lower::parallel_runtime() const {
    string c = R"C(
typedef void (*rj_apply)(uint64_t *, uint64_t);
struct rj_chunk { uint64_t *data; uint64_t len; rj_apply apply; };
static void rj_work(struct rj_chunk *job);
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <process.h>
typedef HANDLE rj_thread;
static unsigned __stdcall rj_worker(void *p) { rj_work(p); return 0; }
static bool rj_launch(rj_thread *id, struct rj_chunk *job) {
    *id = (HANDLE)_beginthreadex(NULL, 0, rj_worker, job, 0, NULL);
    return *id != NULL;
}
static bool rj_join(rj_thread id) {
    DWORD result = WaitForSingleObject(id, INFINITE);
    return CloseHandle(id) && result == WAIT_OBJECT_0;
}
#else
#include <pthread.h>
typedef pthread_t rj_thread;
static void *rj_worker(void *p) { rj_work(p); return NULL; }
static bool rj_launch(rj_thread *id, struct rj_chunk *job) {
    return pthread_create(id, NULL, rj_worker, job) == 0;
}
static bool rj_join(rj_thread id) { return pthread_join(id, NULL) == 0; }
#endif
)C";
    if (pooled) c += R"C(
#ifdef _WIN32
typedef CONDITION_VARIABLE rj_condition;
static SRWLOCK rj_lock = SRWLOCK_INIT;
static CONDITION_VARIABLE rj_done = CONDITION_VARIABLE_INIT;
static bool rj_init(rj_condition *c) { InitializeConditionVariable(c); return true; }
static void rj_destroy(rj_condition *c) { (void)c; }
static void rj_enter(void) { AcquireSRWLockExclusive(&rj_lock); }
static void rj_leave(void) { ReleaseSRWLockExclusive(&rj_lock); }
static void rj_wait(rj_condition *c) {
    if (!SleepConditionVariableSRW(c, &rj_lock, INFINITE, 0)) abort();
}
static void rj_notify(rj_condition *c) { WakeConditionVariable(c); }
#else
typedef pthread_cond_t rj_condition;
static pthread_mutex_t rj_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t rj_done = PTHREAD_COND_INITIALIZER;
static bool rj_init(rj_condition *c) { return !pthread_cond_init(c, NULL); }
static void rj_destroy(rj_condition *c) { pthread_cond_destroy(c); }
static void rj_enter(void) { if (pthread_mutex_lock(&rj_lock)) abort(); }
static void rj_leave(void) { if (pthread_mutex_unlock(&rj_lock)) abort(); }
static void rj_wait(rj_condition *c) { if (pthread_cond_wait(c, &rj_lock)) abort(); }
static void rj_notify(rj_condition *c) { if (pthread_cond_signal(c)) abort(); }
#endif

// Only the application thread submits jobs. Each worker has its own signal
// and predicate. No worker reads job storage after the completion barrier.
static struct rj_chunk rj_jobs[31];
static rj_condition rj_start[31];
static bool rj_busy[31], rj_stop;
static rj_thread rj_threads[31];
static unsigned rj_started, rj_remaining;

static void rj_work(struct rj_chunk *job) {
    unsigned i = (unsigned)(job - rj_jobs);
    rj_enter();
    for (;;) {
        while (!rj_busy[i] && !rj_stop) rj_wait(&rj_start[i]);
        if (rj_stop) break;
        struct rj_chunk local = *job;
        rj_leave();
        local.apply(local.data, local.len);
        rj_enter();
        rj_busy[i] = false;
        if (--rj_remaining == 0) rj_notify(&rj_done);
    }
    rj_leave();
}

static bool rj_shutdown(void) {
    rj_enter();
    rj_stop = true;
    for (unsigned i = 0; i < rj_started; ++i) rj_notify(&rj_start[i]);
    rj_leave();
    for (unsigned i = 0; i < rj_started; ++i) {
        if (!rj_join(rj_threads[i])) return false;
        rj_destroy(&rj_start[i]);
    }
    return true;
}

static void rj_map(uint64_t *data, uint64_t len, unsigned workers, rj_apply apply,
                   const char *file, int line, int column) {
    (void)file; (void)line; (void)column;
    if (len < 2 || workers == 1) {
        apply(data, len);
        return;
    }
    if (len < workers) workers = (unsigned)len;
    while (rj_started < workers - 1) {
        unsigned i = rj_started;
        if (!rj_init(&rj_start[i])) break;
        if (!rj_launch(&rj_threads[i], &rj_jobs[i])) {
            rj_destroy(&rj_start[i]);
            break;
        }
        ++rj_started;
    }
    if (workers > rj_started + 1) workers = rj_started + 1;
    uint64_t width = len / workers, extra = len % workers, offset = 0;
    rj_enter();
    rj_remaining = workers - 1;
    for (unsigned i = 0; i < workers - 1; ++i) {
        uint64_t take = width + (i < extra);
        rj_jobs[i] = (struct rj_chunk){data + offset, take, apply};
        offset += take;
        rj_busy[i] = true;
        rj_notify(&rj_start[i]);
    }
    rj_leave();
    apply(data + offset, len - offset);
    rj_enter();
    while (rj_remaining) rj_wait(&rj_done);
    rj_leave();
}
)C";
    else c += R"C(
static void rj_work(struct rj_chunk *job) {
    job->apply(job->data, job->len);
}

static void rj_map(uint64_t *data, uint64_t len, unsigned workers, rj_apply apply,
                   const char *file, int line, int column) {
    if (len < 2 || workers == 1) {
        apply(data, len);
        return;
    }
    if (len < workers) workers = (unsigned)len;
    struct rj_chunk jobs[31];
    rj_thread threads[31];
    unsigned started = 0;
    uint64_t width = len / workers, extra = len % workers, offset = 0;
    for (unsigned i = 0; i + 1 < workers; ++i) {
        uint64_t take = width + (i < extra);
        jobs[i] = (struct rj_chunk){data + offset, take, apply};
        if (!rj_launch(&threads[started], &jobs[i])) break;
        ++started;
        offset += take;
    }
    apply(data + offset, len - offset);
    // Never return past the job storage if the OS cannot confirm completion.
    for (unsigned i = 0; i < started; ++i)
        if (!rj_join(threads[i])) rj_error(file, line, column, "R114", "worker join failed");
}
)C";
    // One indirect call per chunk. The backend can inline the per-item kernel.
    for (auto &id : kernels)
        c += "static void map_" + id + "(uint64_t *p, uint64_t n) {\n"
             "    for (uint64_t i = 0; i < n; ++i) p[i] = f_" + id + "(p[i]);\n}\n";
    return c;
}
}
