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
            if (n.op == Op::call || n.op == Op::discard) {
                const auto &name = n.tok.text;
                mark(name);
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
        walk(walk, d->body);
    }
}

// Sum each function's declared buffers, including mutually exclusive blocks.
// Sibling calls run sequentially, so take their maximum. Main remains active
// during dispatch, but handler sends never call another handler synchronously.
uint64_t Lower::check_graph() {
    struct Path { int depth; uint64_t bytes; };
    std::set<string> active;
    std::map<string, Path> paths;
    std::function<Path(const Token &)> visit = [&](const Token &t) -> Path {
        if (active.count(t.text)) fail(t.at, "E313", "recursive call cycle through '" + t.text + "'");
        if (active.size() >= 64) fail(t.at, "E314", "call chain exceeds 64 functions");
        if (paths.count(t.text)) return paths.at(t.text);
        active.insert(t.text);
        Path longest{1, 0};
        for (auto &callee : calls[t.text]) {
            auto sub = visit(callee);
            longest.depth = std::max(longest.depth, 1 + sub.depth);
            longest.bytes = std::max(longest.bytes, sub.bytes);
        }
        active.erase(t.text);
        if (longest.depth > 64) fail(t.at, "E314", "call chain exceeds 64 functions");
        longest.bytes += buffers.at(t.text);
        return paths[t.text] = longest;
    };
    for (auto &it : names) visit(it.second->name);
    auto bytes = paths.at("main").bytes;
    for (auto *a : agents)
        bytes = std::max(bytes, buffers.at("main") + paths.at(a->name.text).bytes);
    return bytes;
}
}
