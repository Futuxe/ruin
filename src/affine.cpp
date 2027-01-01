#include "lower.hpp"

namespace rj {
namespace {
// One output x, one induction variable i. All identities here are in Z/2^64.
// A failed match always leaves the already checked scalar loop in place.
struct Form {
    uint64_t a, b, c; // a*x + b*i + c
    bool constant() const { return !a && !b; }
};

bool linear(const Node &n, const string &x, const string &i, Form &out) {
    if (n.op == Op::value) {
        if (n.tok.kind == Kind::number) out = {0, 0, number(n.tok)};
        else if (n.tok.text == x) out = {1, 0, 0};
        else if (n.tok.text == i) out = {0, 1, 0};
        else return false;
        return true;
    }
    if (n.op != Op::binary) return false;
    Form l, r;
    if (!linear(n.args[0], x, i, l) || !linear(n.args[1], x, i, r)) return false;
    if (n.tok.text == "+") out = {l.a + r.a, l.b + r.b, l.c + r.c};
    else if (n.tok.text == "-") out = {l.a - r.a, l.b - r.b, l.c - r.c};
    else if (n.tok.text == "*" && (l.constant() || r.constant()))
        out = {l.a * r.c + l.c * r.a, l.b * r.c + l.c * r.b, l.c * r.c};
    else return false;
    return true;
}

bool countdown(const Node &test) {
    return test.op == Op::binary && (test.tok.text == ">" || test.tok.text == "!=") &&
           test.args[0].op == Op::value && test.args[0].tok.kind == Kind::word &&
           test.args[1].tok.kind == Kind::number && !number(test.args[1].tok);
}

string u64(uint64_t value) { return "UINT64_C(" + to_string(value) + ")"; }
}

void Lower::accelerate(const Node &n, size_t mark, const string &first, const string &end) {
    if (!emitting || !speed) return;
    bool down = n.op == Op::loop;
    if (down && !countdown(n.args[0])) return;
    auto &index = down ? n.args[0].args[0].tok : n.tok;
    if (lookup(index).value.type != Type::number) return;

    const Node *update = nullptr;
    bool decremented = false, before = false;
    for (auto &s : n.blocks->body) {
        if (s.op != Op::assign) return;
        if (s.tok.text == index.text) {
            // Prove the exact trip count. No wrap before the zero test.
            Form step;
            if (!down || decremented || !linear(s.args[0], "", index.text, step) ||
                step.b != 1 || step.c != UINT64_MAX) return;
            decremented = true;
        } else {
            if (update || lookup(s.tok).value.type != Type::number) return;
            update = &s;
            before = decremented;
        }
    }
    if (down != decremented || !update) return;
    Form f;
    if (!linear(update->args[0], update->tok.text, index.text, f)) return;
    if (before) f.c -= f.b;
    // Leave simple induction and last-value assignment to the C optimizer.
    if (!f.a || (f.a == 1 && !f.b)) return;

    auto x = lookup(update->tok).value.code;
    string i = down ? lookup(index).value.code : first;
    string steps = down ? i : "(" + end + " > " + i + " ? " + end + " - " + i + " : 0)";
    code.resize(mark);
    uses.insert("advance");
    line(x + " = rj_advance(" + steps + ", " + x + ", " + i + ", " +
         (down ? "UINT64_MAX" : "UINT64_C(1)") + ", " + u64(f.a) + ", " +
         u64(f.b) + ", " + u64(f.c) + ");");
    if (down) line(i + " = 0;");
}
}
