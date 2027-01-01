#pragma once
#include "syntax.hpp"
#include <map>
#include <set>

namespace rj {
struct Value { Type type; string code; };
struct Binding { Value value; bool writable; string count{}; };

string ctype(Type type);
string signature(const Decl &d);
// Physical storage is private. The public parameter type never changes.
struct Mailbox {
    const Decl *decl;
    unsigned width;
};
string scheduler(const vector<Mailbox> &boxes, bool discard, bool forwards, bool partial);
string runtime(const vector<string> &files, bool machine, const std::set<string> &uses);

// Name resolution, type checking and lowering share a walk. Code is buffered
// until every declaration and the complete call graph have been checked.
class Lower {
    std::map<string, const Decl *> names;
    vector<const Decl *> agents;
    std::map<string, vector<Token>> calls;
    vector<std::map<string, Binding>> scopes;
    std::set<string> uses, live, reads_payload;
    std::map<string, uint64_t> max_payload;
    bool forwards = false;
    uint64_t unsigned_bound(const Node &value);
    unsigned payload_width(const Decl &agent) const;
    std::map<string, uint64_t> buffers;
    bool emitting = true, has_agents = false;
    const bool speed;
    bool machine_errors = false;
    // Keep locations of bounds checks while emitting one innermost range.
    struct Range {
        string index;
        std::set<string> capacities;
        vector<std::pair<size_t, size_t>> checks;
        bool nested = false;
    };
    Range *range = nullptr;
    void version_range(const Range &plan, size_t mark, const string &end);
    void accelerate(const Node &n, size_t mark, const string &first = {}, const string &end = {});
    const Decl *current = nullptr;
    string code;
    int indent = 0, serial = 0, loops = 0;
    uint64_t local_bytes = 0;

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
    uint64_t check_graph();
    void mark_reachable();
public:
    explicit Lower(bool optimize) : speed(optimize) {}
    Compilation generate(const vector<Decl> &program, const vector<string> &files, bool machine, bool check);
};
}
