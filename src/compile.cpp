#include "lower.hpp"
#include <charconv>

namespace rj {
string ctype(Type t) {
    switch (t.tag) {
        case Type::number: return "uint64_t";
        case Type::integer: return "int64_t";
        case Type::boolean: return "bool";
        case Type::str: return "const char *";
        case Type::record: return "struct r_" + t.name;
        default: return "void";
    }
}

string signature(const Decl &d) {
    string s = (d.external ? "extern " : "static ") + ctype(d.result) +
               (d.external ? " rj_native_" : " f_") + d.name.text + "(";
    if (d.params.empty()) s += "void";
    for (auto &p : d.params) {
        if (&p != &d.params.front()) s += ", ";
        if (array_type(p.type)) {
            s += p.type == Type::bytes ? "uint8_t *" : "uint64_t *";
            s += "v_" + p.name.text + ", uint64_t n_" + p.name.text;
        } else s += ctype(p.type) + " v_" + p.name.text;
    }
    return s + ")";
}

void Lower::line(const string &text) { if (emitting && !text.empty()) code += string(4 * indent, ' ') + text + "\n"; }
string Lower::site(const Token &t) {
    if (!emitting) return {};
    uses.insert("error");
    return "RJ_FILE_" + to_string(t.at.file) + ", " + to_string(t.at.line) + ", " + to_string(t.at.column);
}
string Lower::trap(const Token &t, string id, string message) {
    if (!emitting) return {};
    return "rj_error(" + site(t) + ", " + cstr(id) + ", " + cstr(message) + ");";
}

Value Lower::temp(Type type, const string &rhs) {
    if (!emitting) return {type, {}};
    if (type == Type::unit) {
        line(rhs + ";");
        return {type, ""};
    }
    string id = "t" + to_string(++serial);
    line(ctype(type) + " " + id + " = " + rhs + ";");
    return {type, id};
}

void Lower::bind(const Token &name, Binding binding) {
    for (const auto &scope : scopes)
        if (scope.count(name.text)) fail(name.at, "E301", "duplicate binding '" + name.text + "'");
    scopes.back().emplace(name.text, std::move(binding));
}
Binding Lower::lookup(const Token &name) {
    for (auto it = scopes.rbegin(); it != scopes.rend(); ++it) {
        auto found = it->find(name.text);
        if (found != it->end()) return found->second;
    }
    fail(name.at, "E302", "unknown variable '" + name.text + "'");
}

Value Lower::literal(const Token &t) {
    if (t.kind == Kind::literal) return {Type::str, emitting ? cstr(unquote(t)) : string{}};
    if (t.kind == Kind::number) return {Type::number, "UINT64_C(" + to_string(number(t)) + ")"};
    if (t.kind == Kind::signed_number) {
        auto end = t.text.data() + t.text.size();
        if (t.text.size() >= 3 && t.text.compare(t.text.size() - 3, 3, "i64") == 0) end -= 3;
        int64_t value;
        auto parsed = std::from_chars(t.text.data(), end, value);
        if (parsed.ec != std::errc{} || parsed.ptr != end)
            fail(t.at, "E202", "literal outside the i64 range");
        if (value == INT64_MIN) return {Type::integer, "INT64_MIN"};
        return {Type::integer, string(value < 0 ? "(-INT64_C(" : "(INT64_C(") +
                to_string(value < 0 ? -value : value) + "))"};
    }
    if (t.text == "true" || t.text == "false") return {Type::boolean, t.text};
    fail(t.at, "E303", "state initializer must be a scalar literal");
}

string Lower::expect(const Node &n, Type type) {
    auto v = expr(n);
    if (v.type != type)
        fail(n.tok.at, "E304", "expected " + type_name(type) + ", got " + type_name(v.type));
    return v.code;
}

string Lower::element(const Node &n) {
    auto b = lookup(n.tok);
    if (b.count.empty()) fail(n.tok.at, "E305", "indexing requires an array or list");
    auto index = expect(n.args[0], Type::number);
    auto mark = code.size();
    line("if (" + index + " >= " + b.count + ") " +
         trap(n.tok, "R101", b.value.type == Type::sequence ? "list index out of bounds" : "buffer index out of bounds"));
    if (range && b.value.type != Type::sequence && range->index == index) {
        range->capacities.insert(b.count);
        range->checks.emplace_back(mark, code.size());
    }
    return b.data() + "[" + index + "]";
}

Value Lower::checked_math(const Token &t, const string &x, const string &y) {
    string fn = t.text == "+" ? "add" : t.text == "-" ? "sub" : "mul";
    uses.insert(fn);
    return temp(Type::integer, "rj_" + fn + "(" + x + ", " + y + ", " + site(t) + ")");
}

Value Lower::expr(const Node &n) {
    const auto &op = n.tok.text;
    if (n.op == Op::value) {
        if (n.tok.kind != Kind::word || op == "true" || op == "false") return literal(n.tok);
        auto v = lookup(n.tok).value;
        if (current->agent() && current->params[0].name.text == op)
            reads_payload.insert(current->name.text);
        if (v.type == Type::arena) fail(n.tok.at, "E340", "an arena can only provide list storage");
        if (array_type(v.type) || v.type == Type::sequence) fail(n.tok.at, "E305", "use an index or len(name)");
        return v;
    }
    if (n.op == Op::index) return temp(lookup(n.tok).item, element(n));
    if (n.op == Op::field) return field(n);
    if (n.op == Op::call) {
        auto v = call(n);
        if (v.type == Type::unit) fail(n.tok.at, "E306", "this call produces no value");
        return v;
    }
    if (n.op == Op::unary) {
        if (op == "-") return checked_math(n.tok, "0", expect(n.args[0], Type::integer));
        return temp(Type::boolean, "!" + expect(n.args[0], Type::boolean));
    }
    auto &lhs = n.args[0];
    auto &rhs = n.args[1];
    // Materialize each effectful operation before combining operands in C.
    if (op == "&&" || op == "||") {
        auto result = temp(Type::boolean, expect(lhs, Type::boolean));
        line("if (" + string(op == "&&" ? "" : "!") + result.code + ") {");
        ++indent;
        auto r = expect(rhs, Type::boolean);
        line(result.code + " = " + r + ";");
        --indent;
        line("}");
        return result;
    }
    if (op == "==" || op == "!=") {
        auto left = expr(lhs);
        if (left.type == Type::record) fail(n.tok.at, "E304", "compare individual fields");
        auto right = expect(rhs, left.type);
        if (left.type == Type::str) {
            uses.insert("strings");
            return temp(Type::boolean, "strcmp(" + left.code + ", " + right + ") " + op + " 0");
        }
        return {Type::boolean, "(" + left.code + " " + op + " " + right + ")"};
    }
    auto value = expr(lhs);
    if (value.type != Type::number && value.type != Type::integer)
        fail(lhs.tok.at, "E304", "expected u64 or i64, got " + type_name(value.type));
    auto left = value.code;
    auto right = expect(rhs, value.type);
    if (value.type == Type::integer && (op == "+" || op == "-" || op == "*"))
        return checked_math(n.tok, left, right);
    if (op == "/" || op == "%") {
        // A variable divisor also avoids a C diagnostic on a literal zero.
        right = temp(value.type, right).code;
        line("if (!" + right + ") " + trap(n.tok, "R102", "division by zero"));
        if (value.type == Type::integer)
            line("if (" + left + " == INT64_MIN && " + right + " == -1) " +
                 trap(n.tok, "R110", "signed integer overflow"));
    }
    bool cmp = op == "<" || op == ">" || op == "<=" || op == ">=";
    // Inline pure operators. Effectful operands have already been evaluated in
    // order. Keep division materialized immediately after its runtime guards.
    if (op == "/" || op == "%") return temp(value.type, left + " " + op + " " + right);
    return {cmp ? Type::boolean : value.type, "(" + left + " " + op + " " + right + ")"};
}

bool Lower::statements(const vector<Node> &block, bool scoped) {
    if (scoped) scopes.emplace_back();
    size_t base = cleanups.size();
    bool returned = false;
    for (const auto &n : block) {
        auto &t = n.tok;
        if (returned) fail(t.at, "E307", "unreachable statement after control transfer");
        switch (n.op) {
        case Op::bind: {
            validate_type(n.annotation, t);
            bool state = n.args[0].tok.text == "state";
            if (state && n.args[1].op != Op::value)
                fail(t.at, "E303", "state initializer must be a scalar literal");
            Value v = state ? literal(n.args[1].tok) : expr(n.args[1]);
            if (n.annotation != Type::unit && n.annotation != v.type)
                fail(t.at, "E304", "expected " + type_name(n.annotation) + ", got " + type_name(v.type));
            string id = "v_" + t.text;
            Binding binding{{v.type, id}, n.args[0].tok.text != "let"};
            if ((has_agents || (speed && emitting)) && !binding.writable && v.type == Type::number)
                binding.max_value = unsigned_bound(n.args[1]);
            bind(t, std::move(binding));
            line(string(state ? "static " : "") + ctype(v.type) + " " + id + " = " + v.code + ";");
            break;
        }
        case Op::arena: declare_arena(n); break;
        case Op::list: declare_list(n); break;
        case Op::buffer: {
            auto count = number(n.args[0].tok);
            bool bytes = n.annotation == Type::bytes;
            uint64_t width = bytes ? 1 : 8;
            if (count > (max_local_buffer_bytes - local_bytes) / width)
                fail(t.at, "E308", "exceeds 32768 local buffer bytes per function");
            local_bytes += count * width;
            string id = "v_" + t.text;
            Binding binding{{n.annotation, id}, true, "UINT64_C(" + to_string(count) + ")"};
            binding.max_count = count;
            bind(t, std::move(binding));
            line(string(bytes ? "uint8_t " : "uint64_t ") + id + "[" + to_string(count) + "] = {0};");
            break;
        }
        case Op::assign: {
            auto b = lookup(t);
            if (!b.writable) fail(t.at, "E309", "immutable '" + t.text + "', declare it with var to assign");
            if (!b.count.empty()) fail(t.at, "E305", "assign to a buffer element");
            auto rhs = expect(n.args[0], b.value.type);
            line(b.value.code + " = " + rhs + ";");
            break;
        }
        case Op::store: {
            auto dest = element(n);
            auto b = lookup(t);
            auto value = expect(n.args[1], b.item);
            list_write(b, n.args[1]);
            if (b.value.type == Type::bytes)
                line("if (" + value + " > 255) " + trap(t, "R106", "byte must fit in 0..255"));
            line(dest + " = " + value + ";");
            break;
        }
        case Op::discard:
            if (call(n).type != Type::unit) fail(t.at, "E310", "use this result in an expression or binding");
            returned = t.text == "fail";
            break;
        case Op::result:
            if (current->result == Type::unit) {
                if (!n.args.empty()) fail(t.at, "E311", "this function returns no value");
                release(0);
                line("return;");
            } else {
                if (n.args.empty()) fail(t.at, "E311", "expected return value");
                auto value = expect(n.args[0], current->result);
                release(0);
                line("return " + value + ";");
            }
            returned = true;
            break;
        case Op::branch: {
            auto test = expect(n.args[0], Type::boolean);
            line("if (" + test + ") {");
            ++indent;
            bool yes = statements(n.blocks->body);
            --indent;
            if (!n.blocks->other.empty()) {
                line("} else {");
                ++indent;
                bool no = statements(n.blocks->other);
                --indent;
                returned = yes && no;
            }
            line("}");
            break;
        }
        case Op::control:
            if (loop_bases.empty()) fail(t.at, "E327", t.text + " requires an enclosing loop");
            release(loop_bases.back());
            line(t.text + ";");
            returned = true;
            break;
        case Op::range: {
            auto start = expr(n.args[0]);
            if (start.type != Type::integer && start.type != Type::number)
                fail(n.args[0].tok.at, "E304", "expected an integer range");
            auto first = temp(start.type, start.code);
            auto end = temp(start.type, expect(n.args[1], start.type));
            string id = "v_" + t.text;
            scopes.emplace_back();
            Binding index{{start.type, id}, false};
            if ((has_agents || (speed && emitting)) && start.type == Type::number) {
                // The end is captured once and excluded. An empty range or
                // unknown end needs no narrowing to prove the loop correct.
                auto limit = unsigned_bound(n.args[1]);
                if (limit && limit != UINT64_MAX) index.max_value = limit - 1;
            }
            bind(t, std::move(index));
            size_t mark = code.size();
            Range plan;
            auto *outer = range;
            if (outer) outer->nested = true;
            plan.index = id;
            range = speed && emitting && start.type == Type::number ? &plan : nullptr;
            line("for (" + ctype(start.type) + " " + id + " = " + first.code + "; " +
                 id + " < " + end.code + "; ++" + id + ") {");
            ++indent;
            loop_bases.push_back(cleanups.size());
            statements(n.blocks->body);
            loop_bases.pop_back();
            --indent;
            line("}");
            range = outer;
            if (!plan.checks.empty()) version_range(plan, n, mark, first.code, end.code);
            else accelerate(n, mark, first.code, end.code);
            scopes.pop_back();
            break;
        }
        case Op::loop: {
            if (range) range->nested = true;
            // Keep simple conditions in the loop header. When the test needs
            // statements (calls, checks, short circuiting), run them on every
            // iteration, including after continue.
            size_t mark = code.size();
            ++indent;
            auto test = expect(n.args[0], Type::boolean);
            --indent;
            bool simple = code.size() == mark;
            if (simple) line("while (" + test + ") {");
            else code.insert(mark, string(indent * 4, ' ') + "for (;;) {\n");
            ++indent;
            if (!simple) line("if (!" + test + ") break;");
            loop_bases.push_back(cleanups.size());
            statements(n.blocks->body);
            loop_bases.pop_back();
            --indent;
            line("}");
            accelerate(n, mark);
            break;
        }
        default: throw std::logic_error("unexpected statement");
        }
    }
    if (!returned) release(base);
    cleanups.resize(base);
    if (scoped) scopes.pop_back();
    return returned;
}

void Lower::function(const Decl &d) {
    current = &d;
    local_bytes = list_bytes = 0;
    serial = 0;
    scopes.emplace_back();
    for (const auto &p : d.params) {
        string count = array_type(p.type) ? "n_" + p.name.text : "";
        bind(p.name, {{p.type, "v_" + p.name.text}, false, count});
    }
    if (d.external) {
        scopes.pop_back();
        return;
    }
    if (emitting) line(signature(d) + " {");
    ++indent;
    statements(d.states, false);
    bool returns = statements(d.body);
    if (local_bytes || list_bytes) {
        auto &use = usage[d.name.text];
        use.buffers = local_bytes;
        use.lists = list_bytes;
    }
    if (!returns && d.result != Type::unit) fail(d.name.at, "E312", "missing return on some path");
    --indent;
    line("}\n");
    scopes.pop_back();
}

Compilation Lower::generate(const Declarations &program, const vector<string> &files, bool machine, bool check) {
    machine_errors = machine;
    static const std::set<string> builtins = {
        "print", "write", "assert", "fail", "argc", "arg", "parse_u64", "parse_i64", "to_i64", "to_u64", "len", "read_byte", "write_byte", "read_into", "write_from",
        "invert_bytes", "lower_ascii", "mix_pcm16", "copy_bytes", "fill_bytes", "put_str", "find_byte",
        "parallel_map", "push", "try_push", "try_reserve", "reserved", "clear", "drop_last",
        "send", "try_send", "pending", "discard", "step", "drain"
    };
    string prototypes;
    Compilation result;
    for (auto *decl : program) {
        const auto &d = *decl;
        auto &t = d.name;
        if (builtins.count(t.text) || !names.emplace(t.text, &d).second)
            fail(t.at, "E315", "declaration name already used: " + t.text);
        if (d.capacity > 1048576) fail(t.at, "E316", "exceeds 1048576 message slots per agent");
        has_agents |= d.agent();
    }
    if (!names.count("main")) fail({}, "E317", "add an entry point: fn main() {}");
    auto &main = *names.at("main");
    if (main.record || main.external || main.agent() || main.params.size() || main.result != Type::unit)
        fail(main.name.at, "E317", "entry point must be fn main() without a result");
    mark_reachable();
    prototypes = records(program, check);
    for (auto *decl : program) {
        const auto &d = *decl;
        if (d.record || !live.count(d.name.text)) continue;
        if (d.agent()) {
            if (d.capacity > 1048576 - result.message_slots)
                fail(d.name.at, "E316", "exceeds 1048576 reachable message slots");
            agents.push_back(&d);
            result.message_slots += d.capacity;
        }
        if (!check) {
            auto proto = signature(d) + ";\n";
            prototypes += proto;
            if (d.external) result.native_prototypes += proto;
        }
    }
    for (auto *decl : program) {
        const auto &d = *decl;
        if (d.record) continue;
        emitting = !check && live.count(d.name.text);
        if (emitting) function(d);
        else {
            // Validate dead declarations without pulling in their runtime dependencies.
            std::set<string> saved;
            saved.swap(uses);
            function(d);
            saved.swap(uses);
        }
    }
    check_graph(result);
    result.reachable = live.size();
    result.agents = agents.size();
    vector<Mailbox> boxes;
    for (auto *a : agents) {
        auto width = payload_width(*a);
        result.payload_bytes += width * a->capacity;
        boxes.push_back({a, width});
    }
    if (check) return result;
    emitting = true;
    line(uses.count("args") ? "int main(int argc, char **argv) {" : "int main(void) {");
    ++indent;
    if (uses.count("args")) line("rj_argc = argc; rj_argv = argv;");
    if (uses.count("input") || uses.count("bytes")) line("rj_binary();");
    line("f_main();");
    if (pooled && !kernels.empty())
        line("if (!rj_shutdown()) " + trap(main.name, "R114", "worker join failed"));
    if (!agents.empty())
        line("if (rj_ready()) " + trap(main.name, "R103", "messages pending at exit, drain or discard them"));
    if (uses.count("output"))
        line("if (fflush(stdout) != 0) " + trap(main.name, "R104", "stdout flush failed"));
    line("return 0;");
    --indent;
    line("}");
    // One typedef per optimized declaration allows later writes (including
    // those on other branches) to widen all accesses without a second pass.
    for (size_t i = 0; i < list_bounds.size(); ++i)
        prototypes += "typedef uint" + to_string(8 * unsigned_width(list_bounds[i])) +
                      "_t rj_item_" + to_string(i + 1) + ";\n";
    result.code = runtime(files, machine, uses) + media_runtime(uses, speed) + prototypes + "\n";
    result.threaded = !kernels.empty();
    if (result.threaded) result.code += parallel_runtime();
    result.code += scheduler(boxes, uses.count("discard"), forwards, uses.count("partial"));
    result.code += code;
    return result;
}

Compilation compile(const Declarations &program, const vector<string> &files, bool machine, bool check, bool speed, bool reuse) {
    return Lower(speed, reuse).generate(program, files, machine, check);
}
}
