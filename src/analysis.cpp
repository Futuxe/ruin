#include "lower.hpp"
#include <algorithm>
#include <functional>

namespace rj {
// A call may refer forward, and agents can send to one another in cycles.
// Traverse by worklist so the analysis never recurses down message edges.
void Lower::mark_reachable() {
    vector<const Decl *> pending;
    auto mark = [&](const string &name) {
        auto it = names.find(name);
        if (it != names.end() && live.insert(name).second) pending.push_back(it->second);
    };
    auto walk = [&](auto &self, const vector<Node> &block) -> void {
        for (auto &n : block) {
            if (n.annotation == Type::record) mark(n.annotation.name);
            if (n.op == Op::call || n.op == Op::discard) {
                const auto &name = n.tok.text;
                mark(name);
                if (name == "parallel_map" && n.args.size() == 3) mark(n.args[2].tok.text);
                if (!n.args.empty() && (name == "send" || name == "try_send" ||
                                       name == "pending" || name == "discard"))
                    mark(n.args.front().tok.text);
            }
            if (!n.args.empty()) self(self, n.args);
            if (n.blocks) {
                self(self, n.blocks->body);
                self(self, n.blocks->other);
            }
        }
    };
    mark("main");
    while (!pending.empty()) {
        auto *d = pending.back();
        pending.pop_back();
        if (d->result == Type::record) mark(d->result.name);
        for (auto &p : d->params) if (p.type == Type::record) mark(p.type.name);
        walk(walk, d->body);
    }
}

// Inspect only type-checked u64 expressions. Immutable aliases inherit the
// bound at their definition. Mutable bindings, arbitrary calls and wrapping
// arithmetic remain unknown. The analysis never re-evaluates an expression.
uint64_t Lower::unsigned_bound(const Node &v) {
    if (v.op == Op::value && v.tok.kind == Kind::number) return number(v.tok);
    if (v.op == Op::value && v.tok.kind == Kind::word) return lookup(v.tok).max_value;
    if (v.op == Op::call && v.tok.text == "read_byte") return 256; // includes EOF
    if (v.op == Op::call && (v.tok.text == "len" || v.tok.text == "read_into")) {
        const auto &arg = v.args[0];
        if (arg.op == Op::value && arg.tok.kind == Kind::word)
            return lookup(arg.tok).max_count;
    }
    if (v.op == Op::index && lookup(v.tok).value.type == Type::bytes) return UINT8_MAX;
    if (v.op == Op::binary && v.tok.text == "%" && v.args[1].tok.kind == Kind::number)
        return number(v.args[1].tok) - 1; // zero traps before the value is used
    return UINT64_MAX;
}

unsigned Lower::unsigned_width(uint64_t bound) {
    if (bound <= UINT8_MAX) return 1;
    if (bound <= UINT16_MAX) return 2;
    if (bound <= UINT32_MAX) return 4;
    return 8;
}

unsigned Lower::payload_width(const Decl &a) const {
    auto it = max_payload.find(a.name.text);
    if (!reads_payload.count(a.name.text) || it == max_payload.end()) return 0;
    switch (a.params[0].type.tag) {
        case Type::record: return width(a.params[0].type);
        case Type::number: return unsigned_width(it->second);
        case Type::boolean: return 1;
        case Type::str: return sizeof(const char *);
        default: return 8;
    }
}

// Sum each function's declared buffers, including mutually exclusive blocks.
// Sibling calls run sequentially, so take their maximum. Main remains active
// during dispatch, but handler sends never call another handler synchronously.
void Lower::check_graph(Compilation &result) {
    struct Path { int depth; uint64_t bytes, heap; };
    const FunctionUse empty;
    auto resources = [&](const string &name) -> const FunctionUse & {
        auto it = usage.find(name);
        return it == usage.end() ? empty : it->second;
    };
    std::set<string> active;
    std::map<string, Path> paths;
    std::function<Path(const Token &)> visit = [&](const Token &t) -> Path {
        if (active.count(t.text)) fail(t.at, "E313", "recursive call cycle through '" + t.text + "'");
        if (active.size() >= 64) fail(t.at, "E314", "call chain exceeds 64 functions");
        auto &use = resources(t.text);
        // A leaf still counts toward the chain depth checked above.
        if (use.calls.empty()) return {1, use.buffers, use.lists};
        auto cached = paths.find(t.text);
        if (cached != paths.end()) return cached->second;
        active.insert(t.text);
        Path longest{1, 0, 0};
        for (auto &callee : use.calls) {
            auto sub = visit(callee);
            longest.depth = std::max(longest.depth, 1 + sub.depth);
            longest.bytes = std::max(longest.bytes, sub.bytes);
            longest.heap = std::max(longest.heap, sub.heap);
        }
        active.erase(t.text);
        if (longest.depth > 64) fail(t.at, "E314", "call chain exceeds 64 functions");
        longest.bytes += use.buffers;
        if (use.lists > UINT64_MAX - longest.heap) fail(t.at, "E336", "list byte limit overflow");
        longest.heap += use.lists;
        return paths[t.text] = longest;
    };
    // Visit dead call chains too, so recursion and depth errors remain visible.
    for (auto &entry : usage) visit(names.at(entry.first)->name);
    auto main = visit(names.at("main")->name);
    const auto &local = resources("main");
    result.buffer_bytes = main.bytes;
    result.list_bytes = main.heap;
    for (auto *a : agents) {
        auto handler = visit(a->name);
        result.buffer_bytes = std::max(result.buffer_bytes, local.buffers + handler.bytes);
        if (handler.heap > UINT64_MAX - local.lists) fail(a->name.at, "E336", "list byte limit overflow");
        result.list_bytes = std::max(result.list_bytes, local.lists + handler.heap);
    }
}
}
