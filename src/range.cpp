#include "lower.hpp"

namespace rj {
// A range index is immutable and strictly less than its captured end. If all
// directly indexed arrays cover that end, none of those accesses can fail.
// Keep a checked fallback: even an oversized range can break/return before
// reaching a bad index, or skip the access and have observable side effects.
void Lower::version_range(const Range &plan, size_t mark, const string &end) {
    // Limit generated code growth and never duplicate another loop.
    if (plan.nested || code.size() - mark > 4096 || plan.capacities.size() > 8) return;
    string condition;
    for (auto &limit : plan.capacities) {
        if (!condition.empty()) condition += " && ";
        condition += end + " <= " + limit;
    }
    string checked = code.substr(mark);
    string fast;
    size_t cursor = mark;
    for (auto check : plan.checks) {
        fast.append(code, cursor, check.first - cursor);
        cursor = check.second;
    }
    fast.append(code, cursor);
    code.resize(mark);
    auto block = [&](const string &body) {
        size_t pos = 0;
        while (pos < body.size()) {
            auto stop = body.find('\n', pos);
            if (stop == string::npos) stop = body.size();
            code += "    ";
            code.append(body, pos, stop - pos);
            code += '\n';
            pos = stop + 1;
        }
    };
    line("if (" + condition + ") {");
    block(fast);
    line("} else {");
    block(checked);
    line("}");
}
}
