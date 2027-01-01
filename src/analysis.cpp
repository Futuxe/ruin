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

// Called only after checking a send. Every reachable producer contributes a
// bound, even inside a handler or a failed try_send. An unknown value always
// widens the entire mailbox. Do not assume wrapping +, -, or * preserve ranges.
uint64_t Lower::unsigned_bound(const Node &v) {
    if (v.op == Op::value && v.tok.kind == Kind::number) return number(v.tok);
    if (v.op == Op::call && v.tok.text == "read_byte") return 256; // includes EOF
    if (v.op == Op::index && lookup(v.tok).value.type == Type::bytes) return UINT8_MAX;
    if (v.op == Op::binary && v.tok.text == "%" && v.args[1].tok.kind == Kind::number)
        return number(v.args[1].tok) - 1; // zero traps before the send
    return UINT64_MAX;
}

unsigned Lower::payload_width(const Decl &a) const {
    auto it = max_payload.find(a.name.text);
    if (!reads_payload.count(a.name.text) || it == max_payload.end()) return 0;
    switch (a.params[0].type.tag) {
        case Type::record: return width(a.params[0].type);
        case Type::number:
            if (it->second <= UINT8_MAX) return 1;
            if (it->second <= UINT16_MAX) return 2;
            if (it->second <= UINT32_MAX) return 4;
            return 8;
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
    std::set<string> active;
    std::map<string, Path> paths;
    std::function<Path(const Token &)> visit = [&](const Token &t) -> Path {
        if (active.count(t.text)) fail(t.at, "E313", "recursive call cycle through '" + t.text + "'");
        if (active.size() >= 64) fail(t.at, "E314", "call chain exceeds 64 functions");
        if (paths.count(t.text)) return paths.at(t.text);
        active.insert(t.text);
        Path longest{1, 0, 0};
        for (auto &callee : calls[t.text]) {
            auto sub = visit(callee);
            longest.depth = std::max(longest.depth, 1 + sub.depth);
            longest.bytes = std::max(longest.bytes, sub.bytes);
            longest.heap = std::max(longest.heap, sub.heap);
        }
        active.erase(t.text);
        if (longest.depth > 64) fail(t.at, "E314", "call chain exceeds 64 functions");
        longest.bytes += buffers.at(t.text);
        if (lists[t.text] > UINT64_MAX - longest.heap) fail(t.at, "E336", "list byte limit overflow");
        longest.heap += lists[t.text];
        return paths[t.text] = longest;
    };
    for (auto &it : names) if (!it.second->record) visit(it.second->name);
    auto bytes = paths.at("main").bytes;
    auto heap = paths.at("main").heap;
    for (auto *a : agents) {
        bytes = std::max(bytes, buffers.at("main") + paths.at(a->name.text).bytes);
        auto extra = paths.at(a->name.text).heap;
        if (extra > UINT64_MAX - lists["main"]) fail(a->name.at, "E336", "list byte limit overflow");
        heap = std::max(heap, lists["main"] + extra);
    }
    result.buffer_bytes = bytes;
    result.list_bytes = heap;
}
}
