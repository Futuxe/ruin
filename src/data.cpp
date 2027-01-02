#include "lower.hpp"
#include <algorithm>

namespace rj {
void Lower::validate_type(const Type &type, const Token &where) {
    if (type != Type::record) return;
    auto d = names.find(type.name);
    if (d == names.end() || !d->second->record)
        fail(where.at, "E333", "unknown struct '" + type.name + "'");
}

string Lower::records(const Declarations &program, bool check) {
    string definitions;
    for (auto *decl : program) {
        const auto &d = *decl;
        validate_type(d.result, d.name);
        if (d.external && d.result == Type::record)
            fail(d.name.at, "E331", "native functions cannot return structs");
        if (d.record && d.params.size() > 64)
            fail(d.name.at, "E334", "a struct can have at most 64 fields");
        std::set<string> fields;
        bool emit = d.record && !check && live.count(d.name.text);
        if (emit) definitions += ctype(d.result) + " {\n";
        for (const auto &p : d.params) {
            validate_type(p.type, p.name);
            if (p.type == Type::record && d.external)
                fail(p.name.at, "E331", "pass individual fields to native functions");
            if (!d.record) continue;
            if (p.type == Type::record)
                fail(p.name.at, "E334", "struct fields must be scalar");
            if (!fields.insert(p.name.text).second)
                fail(p.name.at, "E334", "duplicate field '" + p.name.text + "'");
            if (emit) definitions += "    " + ctype(p.type) + " m_" + p.name.text + ";\n";
        }
        if (emit) definitions += "};\n";
    }
    return definitions;
}

// Host ABI estimate for --resources. Allocation uses the target C sizeof.
unsigned Lower::width(const Type &type) const {
    if (type == Type::boolean) return sizeof(bool);
    if (type == Type::str) return sizeof(const char *);
    if (type != Type::record) return sizeof(uint64_t);
    unsigned bytes = 0, alignment = 1;
    auto round_up = [](unsigned n, unsigned a) { return (n + a - 1) / a * a; };
    for (auto &p : names.at(type.name)->params) {
        unsigned a = p.type == Type::boolean ? alignof(bool) :
                     p.type == Type::str ? alignof(const char *) : alignof(uint64_t);
        alignment = std::max(alignment, a);
        bytes = round_up(bytes, a) + width(p.type);
    }
    return round_up(bytes, alignment);
}

Value Lower::field(const Node &n) {
    auto base = expr(n.args[0]);
    if (base.type != Type::record) fail(n.tok.at, "E335", "field access requires a struct");
    for (auto &p : names.at(base.type.name)->params)
        if (p.name.text == n.tok.text) return {p.type, base.code + ".m_" + p.name.text};
    fail(n.tok.at, "E335", base.type.name + " has no field '" + n.tok.text + "'");
}

string Binding::item_type() const {
    return storage ? "rj_item_" + to_string(storage) : ctype(item);
}

void Lower::list_write(const Binding &list, const Node &value) {
    if (!list.storage) return;
    auto &bound = list_bounds[list.storage - 1];
    if (bound != UINT64_MAX) bound = std::max(bound, unsigned_bound(value));
}

string Binding::data() const {
    if (value.type != Type::sequence) return value.code;
    return "((" + item_type() + " *)" + value.code + ".data)";
}

void Lower::declare_arena(const Node &n) {
    uint64_t bytes = number(n.args[0].tok);
    if (bytes > SIZE_MAX || bytes > UINT64_MAX - list_bytes)
        fail(n.tok.at, "E336", "arena byte limit overflow");
    list_bytes += bytes;
    uses.insert("arena");
    string id = "v_" + n.tok.text;
    bind(n.tok, {{Type::arena, id}, false});
    string cap = "UINT64_C(" + to_string(bytes) + ")";
    line("struct rj_arena " + id + " = {malloc(" + cap + "), 0, " + cap + "};");
    line("if (!" + id + ".data) " + trap(n.tok, "R115", "arena allocation failed"));
    cleanups.push_back("free(" + id + ".data);");
}

void Lower::declare_list(const Node &n) {
    validate_type(n.annotation, n.tok);
    uint64_t count = number(n.args[0].tok);
    auto size = width(n.annotation);
    bool fixed = n.args.size() == 2;
    if (count > SIZE_MAX / size || (!fixed && count > (UINT64_MAX - list_bytes) / size))
        fail(n.tok.at, "E336", "list byte limit overflow");
    uses.insert("list");
    string id = "v_" + n.tok.text;
    string limit = "UINT64_C(" + to_string(count) + ")";
    Binding list{{Type::sequence, id}, true, id + ".len", n.annotation, fixed ? "" : limit, count};
    // Ordinary lists cannot escape their scope. Defer the physical width
    // until every write has been checked. Arena layout remains explicit.
    if (emitting && speed && !fixed && n.annotation == Type::number) {
        list_bounds.push_back(0);
        list.storage = list_bounds.size();
    }
    bind(n.tok, std::move(list));
    if (fixed) {
        auto &where = n.args[1].tok;
        auto pool = lookup(where).value;
        if (pool.type != Type::arena) fail(where.at, "E340", "expected an arena after 'in'");
        string type = ctype(n.annotation);
        string mark = "mark_" + n.tok.text;
        line("size_t " + mark + " = " + pool.code + ".used;");
        line("struct rj_list " + id + " = {rj_take(&" + pool.code + ", " + limit +
             ", sizeof(" + type + "), _Alignof(" + type + ")), 0, " + limit + "};");
        line("if (!" + id + ".data) " + trap(n.tok, "R115", "arena exhausted, include space for alignment"));
        cleanups.push_back(pool.code + ".used = " + mark + ";");
    } else {
        list_bytes += count * size;
        cleanups.push_back("free(" + id + ".data);");
        line("struct rj_list " + id + " = {0};");
    }
}

// Emit a path-specific cleanup. Keep the compile-time ownership stack intact
// for sibling branches until the enclosing block itself has been lowered.
void Lower::release(size_t base) {
    for (size_t i = cleanups.size(); i > base; --i) line(cleanups[i-1]);
}

Value Lower::list_call(const Node &n) {
    auto &name = n.tok.text;
    bool push = name == "push" || name == "try_push";
    unsigned count = push || name == "try_reserve" ? 2 : 1;
    if (n.args.size() != count) fail(n.tok.at, "E320", name + " expects " + to_string(count) + " argument(s)");
    auto b = array(n.args[0], Type::sequence);
    auto id = b.value.code;
    if (name == "reserved") return temp(Type::number, id + ".cap");
    if (name == "clear") line(b.count + " = 0;");
    else if (name == "drop_last") {
        line("if (!" + b.count + ") " + trap(n.tok, "R101", "cannot drop from an empty list"));
        line("--" + b.count + ";");
    } else {
        string value = expect(n.args[1], push ? b.item : Type::number);
        if (push) list_write(b, n.args[1]);
        // Only statement operations can decrease len. Array loads and lengths
        // are captured before any further argument can grow the list.
        string ok = "(" + b.count + " < " + id + ".cap)";
        if (b.limit.empty()) {
            if (!push) return temp(Type::boolean, value + " <= " + id + ".cap");
        } else {
            uses.insert("grow");
            string needed = push ? b.count + " + 1" : value;
            string grow = "rj_grow(&" + id + ", " + needed + ", " + b.limit + ", sizeof(" + b.item_type() + "))";
            if (!push) return temp(Type::boolean, grow);
            ok = "(" + ok + " || (" + b.count + " < " + b.limit + " && " + grow + "))";
        }
        string append = b.data() + "[" + b.count + "++] = " + value + ";";
        if (name == "try_push") {
            auto result = temp(Type::boolean, ok);
            line("if (" + result.code + ") " + append);
            return result;
        }
        line("if (!" + ok + ") " + trap(n.tok, "R112", "list full or allocation failed, use try_push"));
        line(append);
    }
    return {Type::unit, ""};
}
}
