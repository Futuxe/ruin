#include "lower.hpp"

namespace rj {
string ctype(Type t) {
    switch (t) {
        case Type::number: return "uint64_t";
        case Type::boolean: return "bool";
        case Type::str: return "const char *";
        default: return "void";
    }
}

string signature(const Decl &d) {
    string s = "static " + ctype(d.result) + " f_" + d.name.text + "(";
    if (d.params.empty()) s += "void";
    for (auto &p : d.params) {
        if (&p != &d.params.front()) s += ", ";
        s += ctype(p.type) + " v_" + p.name.text;
    }
    return s + ")";
}

void Lower::line(const string &text) { if (emitting) code += string(4 * indent, ' ') + text + "\n"; }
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
    scopes.back().emplace(name.text, binding);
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
    if (!b.count) fail(n.tok.at, "E305", "indexing requires a buffer");
    auto index = expect(n.args[0], Type::number);
    line("if (" + index + " >= " + to_string(b.count) + ") " +
         trap(n.tok, "R101", "buffer index out of bounds"));
    return b.value.code + "[" + index + "]";
}

Value Lower::expr(const Node &n) {
    const auto &op = n.tok.text;
    if (n.op == Op::value) {
        if (n.tok.kind != Kind::word || op == "true" || op == "false") return literal(n.tok);
        auto v = lookup(n.tok).value;
        if (v.type == Type::buffer || v.type == Type::bytes) fail(n.tok.at, "E305", "use an index or len(buffer)");
        return v;
    }
    if (n.op == Op::index) return temp(Type::number, element(n));
    if (n.op == Op::call) {
        auto v = call(n);
        if (v.type == Type::unit) fail(n.tok.at, "E306", "this call produces no value");
        return v;
    }
    if (n.op == Op::unary) return temp(Type::boolean, "!" + expect(n.args[0], Type::boolean));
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
        auto right = expect(rhs, left.type);
        if (left.type == Type::str) {
            uses.insert("strings");
            return temp(Type::boolean, "strcmp(" + left.code + ", " + right + ") " + op + " 0");
        }
        return temp(Type::boolean, left.code + " " + op + " " + right);
    }
    auto left = expect(lhs, Type::number);
    auto right = expect(rhs, Type::number);
    if (op == "/" || op == "%") {
        // A variable divisor also avoids a C diagnostic on a literal zero.
        right = temp(Type::number, right).code;
        line("if (!" + right + ") " + trap(n.tok, "R102", "division by zero"));
    }
    bool cmp = op == "<" || op == ">" || op == "<=" || op == ">=";
    return temp(cmp ? Type::boolean : Type::number, left + " " + op + " " + right);
}

bool Lower::statements(const vector<Node> &block, bool scoped) {
    if (scoped) scopes.emplace_back();
    bool returned = false;
    for (const auto &n : block) {
        auto &t = n.tok;
        if (returned) fail(t.at, "E307", "unreachable statement after return");
        switch (n.op) {
        case Op::bind: {
            bool state = n.args[0].tok.text == "state";
            if (state && n.args[1].op != Op::value)
                fail(t.at, "E303", "state initializer must be a scalar literal");
            Value v = state ? literal(n.args[1].tok) : expr(n.args[1]);
            if (n.annotation != Type::unit && n.annotation != v.type)
                fail(t.at, "E304", "expected " + type_name(n.annotation) + ", got " + type_name(v.type));
            string id = "v_" + t.text;
            bind(t, {{v.type, id}, n.args[0].tok.text != "let"});
            line(string(state ? "static " : "") + ctype(v.type) + " " + id + " = " + v.code + ";");
            break;
        }
        case Op::buffer: {
            auto count = number(n.args[0].tok);
            bool bytes = n.annotation == Type::bytes;
            uint64_t width = bytes ? 1 : 8;
            if (count > (32768 - local_bytes) / width)
                fail(t.at, "E308", "exceeds 32768 local buffer bytes per function");
            local_bytes += count * width;
            string id = "v_" + t.text;
            bind(t, {{n.annotation, id}, true, count});
            line(string(bytes ? "uint8_t " : "uint64_t ") + id + "[" + to_string(count) + "] = {0};");
            break;
        }
        case Op::assign: {
            auto b = lookup(t);
            if (!b.writable) fail(t.at, "E309", "immutable '" + t.text + "', declare it with var to assign");
            if (b.count) fail(t.at, "E305", "assign to a buffer element");
            auto rhs = expect(n.args[0], b.value.type);
            line(b.value.code + " = " + rhs + ";");
            break;
        }
        case Op::store: {
            auto dest = element(n);
            auto value = expect(n.args[1], Type::number);
            if (lookup(t).value.type == Type::bytes)
                line("if (" + value + " > 255) " + trap(t, "R106", "byte must fit in 0..255"));
            line(dest + " = " + value + ";");
            break;
        }
        case Op::discard:
            if (call(n).type != Type::unit) fail(t.at, "E310", "use this result in an expression or binding");
            break;
        case Op::result:
            if (current->result == Type::unit) {
                if (!n.args.empty()) fail(t.at, "E311", "this function returns no value");
                line("return;");
            } else {
                if (n.args.empty()) fail(t.at, "E311", "expected return value");
                auto value = expect(n.args[0], current->result);
                line("return " + value + ";");
            }
            returned = true;
            break;
        case Op::branch: {
            auto test = expect(n.args[0], Type::boolean);
            line("if (" + test + ") {");
            ++indent;
            bool yes = statements(n.body);
            --indent;
            if (!n.other.empty()) {
                line("} else {");
                ++indent;
                bool no = statements(n.other);
                --indent;
                returned = yes && no;
            }
            line("}");
            break;
        }
        case Op::loop: {
            line("for (;;) {");
            ++indent;
            auto test = expect(n.args[0], Type::boolean);
            line("if (!" + test + ") break;");
            statements(n.body);
            --indent;
            line("}");
            break;
        }
        default: throw std::logic_error("unexpected statement");
        }
    }
    if (scoped) scopes.pop_back();
    return returned;
}

void Lower::function(const Decl &d) {
    current = &d;
    local_bytes = 0;
    serial = 0;
    scopes.emplace_back();
    if (emitting) line(signature(d) + " {");
    ++indent;
    for (const auto &p : d.params) bind(p.name, {{p.type, "v_" + p.name.text}, false});
    statements(d.states, false);
    bool returns = statements(d.body);
    buffers[d.name.text] = local_bytes;
    if (!returns && d.result != Type::unit) fail(d.name.at, "E312", "missing return on some path");
    --indent;
    line("}\n");
    scopes.pop_back();
}

Compilation Lower::generate(const vector<Decl> &program, const vector<string> &files, bool machine, bool check) {
    static const std::set<string> builtins = {
        "print", "write", "assert", "argc", "arg", "parse_u64", "len", "read_byte", "write_byte", "read_into", "write_from",
        "send", "try_send", "pending", "discard", "step", "drain"
    };
    string prototypes;
    Compilation result;
    for (auto &d : program) {
        auto &t = d.name;
        if (builtins.count(t.text) || !names.emplace(t.text, &d).second)
            fail(t.at, "E315", "function or agent name already used: " + t.text);
        if (d.capacity > 1048576) fail(t.at, "E316", "exceeds 1048576 message slots per agent");
        has_agents |= d.agent();
    }
    if (!names.count("main")) fail({}, "E317", "add an entry point: fn main() {}");
    auto &main = *names.at("main");
    if (main.agent() || main.params.size() || main.result != Type::unit)
        fail(main.name.at, "E317", "entry point must be fn main() without a result");
    mark_reachable();
    for (auto &d : program) {
        if (!live.count(d.name.text)) continue;
        if (d.agent()) {
            if (d.capacity > 1048576 - result.message_slots)
                fail(d.name.at, "E316", "exceeds 1048576 reachable message slots");
            agents.push_back(&d);
            result.message_slots += d.capacity;
        }
        if (!check) prototypes += signature(d) + ";\n";
    }
    for (auto &d : program) {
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
    result.buffer_bytes = check_graph();
    result.reachable = live.size();
    result.agents = agents.size();
    if (check) return result;
    emitting = true;
    line(uses.count("args") ? "int main(int argc, char **argv) {" : "int main(void) {");
    ++indent;
    if (uses.count("args")) line("rj_argc = argc; rj_argv = argv;");
    if (uses.count("input") || uses.count("bytes")) line("rj_binary();");
    line("f_main();");
    if (!agents.empty())
        line("if (rj_ready()) " + trap(main.name, "R103", "messages pending at exit, drain or discard them"));
    if (uses.count("output"))
        line("if (fflush(stdout) != 0) " + trap(main.name, "R104", "stdout flush failed"));
    line("return 0;");
    --indent;
    line("}");
    result.code = runtime(files, machine, uses) + prototypes + "\n";
    result.code += scheduler(agents, uses.count("discard"));
    result.code += code;
    return result;
}

Compilation compile(const vector<Decl> &program, const vector<string> &files, bool machine, bool check) {
    return Lower().generate(program, files, machine, check);
}
}
