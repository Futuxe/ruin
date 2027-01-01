#include "lower.hpp"

namespace rj {
namespace {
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
    if (emitting) kernels.insert(name);
    line("if (" + workers + " < 1 || " + workers + " > 32) " +
         trap(n.args[1].tok, "R113", "parallel_map workers must be in 1..32"));
    line("rj_map(" + b.data() + ", " + b.count + ", (unsigned)" + workers + ", map_" + name +
         ", " + site(n.tok) + ");");
    return {Type::unit, ""};
}

string Lower::parallel_runtime() const {
    string c = R"C(
typedef void (*rj_apply)(uint64_t *, uint64_t);
struct rj_chunk { uint64_t *data; uint64_t len; rj_apply apply; };
static void rj_work(struct rj_chunk *job) {
    job->apply(job->data, job->len);
}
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
