#pragma once
#include "syntax.hpp"
#include <map>
#include <set>

namespace rj {
constexpr uint64_t max_local_buffer_bytes = 32768;
struct Value { Type type; string code; };
struct Binding {
    Value value;
    bool writable;
    string count{};
    Type item = Type::number;
    string limit{};
    uint64_t max_count = UINT64_MAX; // array or list capacity in elements
    uint64_t max_value = UINT64_MAX; // inclusive upper bound for immutable u64
    size_t storage = 0; // one-based index of a private list storage type
    string item_type() const;
    string data() const;
};

string ctype(Type type);
string signature(const Decl &d);
// Physical storage is private. The public parameter type never changes.
struct Mailbox {
    const Decl *decl;
    unsigned width;
};
string scheduler(const vector<Mailbox> &boxes, bool discard, bool forwards, bool partial);
string media_runtime(const std::set<string> &uses, bool speed);
string runtime(const vector<string> &files, bool machine, const std::set<string> &uses);

// Name resolution, type checking and lowering share a walk. Code is buffered
// until every declaration and the complete call graph have been checked.
class Lower {
    std::map<string, const Decl *> names;
    vector<const Decl *> agents;
    // Leaf functions without declared storage need no call-graph entry.
    struct FunctionUse {
        vector<Token> calls;
        uint64_t buffers = 0, lists = 0;
    };
    std::map<string, FunctionUse> usage;
    vector<std::map<string, Binding>> scopes;
    std::set<string> uses, live, reads_payload;
    std::map<string, uint64_t> max_payload;
    bool forwards = false;
    uint64_t unsigned_bound(const Node &value);
    static unsigned unsigned_width(uint64_t bound);
    vector<uint64_t> list_bounds;
    void list_write(const Binding &list, const Node &value);
    unsigned payload_width(const Decl &agent) const;
    vector<string> cleanups;
    vector<size_t> loop_bases;
    void release(size_t base);
    void declare_arena(const Node &n);
    void declare_list(const Node &n);
    std::set<string> kernels, validated;
    Value parallel_map(const Node &n);
    string parallel_runtime() const;
    Value list_call(const Node &n);
    Value field(const Node &n);
    void validate_type(const Type &type, const Token &where);
    string records(const Declarations &program, bool check);
    unsigned width(const Type &type) const;
    bool emitting = true, has_agents = false;
    const bool speed, pooled;
    bool machine_errors = false;
    // Keep locations of bounds checks while emitting one innermost range.
    struct Range {
        string index;
        std::set<string> capacities;
        vector<std::pair<size_t, size_t>> checks;
        bool nested = false;
    };
    Range *range = nullptr;
    bool count_bytes(const Node &loop, const string &first, const string &end);
    void version_range(const Range &plan, const Node &loop, size_t mark, const string &first, const string &end);
    void accelerate(const Node &n, size_t mark, const string &first = {}, const string &end = {});
    const Decl *current = nullptr;
    string code;
    int indent = 0, serial = 0;
    uint64_t local_bytes = 0, list_bytes = 0;

    void line(const string &text);
    string site(const Token &t);
    string trap(const Token &t, string id, string message);
    Value temp(Type type, const string &rhs);
    void bind(const Token &name, Binding binding);
    Binding lookup(const Token &name);
    Value literal(const Token &t);
    Value expr(const Node &n);
    Value checked_math(const Token &t, const string &x, const string &y);
    string expect(const Node &n, Type type);
    Binding array(const Node &n, Type type);
    string element(const Node &n);
    Value call(const Node &n);
    Value agent_call(const Node &n);
    bool statements(const vector<Node> &block, bool scoped = true);
    void function(const Decl &d);
    void check_graph(Compilation &result);
    void mark_reachable();
public:
    Lower(bool optimize, bool reuse) : speed(optimize), pooled(reuse) {}
    Compilation generate(const Declarations &program, const vector<string> &files, bool machine, bool check);
};
}
