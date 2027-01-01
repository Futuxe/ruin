#include "lower.hpp"

namespace rj {
// Recognize only a pure count of a literal byte predicate. The guard emitted
// by version_range proves every index valid. All Ruin byte arrays (including
// borrowed ones) have at most 32768 elements, so the partial fits in u16.
// The one final u64 addition preserves wrapping even for a nonzero seed.
bool Lower::count_bytes(const Node &loop, const string &first, const string &end) {
    static_assert(max_local_buffer_bytes <= UINT16_MAX);
    auto &body = loop.blocks->body;
    if (body.size() != 1 || body[0].op != Op::branch) return false;
    auto &branch = *body[0].blocks;
    if (!branch.other.empty() || branch.body.size() != 1) return false;
    auto &test = body[0].args[0];
    if (test.op != Op::binary || (test.tok.text != "==" && test.tok.text != "!=")) return false;
    auto &load = test.args[0];
    auto &needle = test.args[1];
    if (load.op != Op::index || load.args[0].op != Op::value ||
        load.args[0].tok.text != loop.tok.text || needle.op != Op::value ||
        needle.tok.kind != Kind::number || number(needle.tok) > 255) return false;
    auto data = lookup(load.tok).value;
    if (data.type != Type::bytes) return false;
    auto &update = branch.body[0];
    if (update.op != Op::assign) return false;
    auto &sum = update.args[0];
    if (sum.op != Op::binary || sum.tok.text != "+" || sum.args[0].op != Op::value ||
        sum.args[0].tok.text != update.tok.text || sum.args[1].op != Op::value ||
        sum.args[1].tok.kind != Kind::number || number(sum.args[1].tok) != 1) return false;
    auto total = lookup(update.tok).value;
    if (total.type != Type::number) return false;

    string i = "v_" + loop.tok.text;
    ++indent;
    line("uint16_t rj_matches = 0;");
    line("for (uint64_t " + i + " = " + first + "; " + i + " < " + end + "; ++" + i + ")");
    line("    rj_matches += (" + data.code + "[" + i + "] " + test.tok.text + " " +
         to_string(number(needle.tok)) + ");");
    line(total.code + " += rj_matches;");
    --indent;
    return true;
}

// A range index is immutable and strictly less than its captured end. If all
// directly indexed arrays cover that end, none of those accesses can fail.
// Keep a checked fallback: even an oversized range can break/return before
// reaching a bad index, or skip the access and have observable side effects.
void Lower::version_range(const Range &plan, const Node &loop, size_t mark,
                          const string &first, const string &end) {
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
    if (!count_bytes(loop, first, end)) block(fast);
    line("} else {");
    block(checked);
    line("}");
}
}
