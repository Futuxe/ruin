#include "lower.hpp"

namespace rj {
static void arity(const Node &n, size_t count) {
    if (n.args.size() != count)
        fail(n.tok.at, "E320", n.tok.text + " expects " + to_string(count) +
             " argument(s), got " + to_string(n.args.size()));
}

Value Lower::call(const Node &n) {
    auto &t = n.tok;
    auto &name = t.text;
    auto &a = n.args;
    if (name == "print" || name == "write") {
        arity(n, 1);
        uses.insert("output");
        auto v = expr(a[0]);
        bool nl = name == "print";
        string io;
        if (v.type == Type::number || v.type == Type::integer) {
            if (speed) {
                uses.insert("decimal");
                string negative = v.type == Type::number ? "false" : "(" + v.code + " < 0)";
                line("if (!rj_decimal((uint64_t)" + v.code + ", " + negative + ", " +
                     (nl ? "true" : "false") + ")) " + trap(t, "R104", "stdout write failed"));
                return {Type::unit, ""};
            }
            string spec = v.type == Type::number ? "PRIu64" : "PRId64";
            io = "printf(\"%\" " + spec + " " + cstr(nl ? "\n" : "") + ", " + v.code + ")";
        } else {
            auto s = v.type == Type::str ? v.code : "(" + v.code + " ? \"true\" : \"false\")";
            io = nl ? "puts(" + s + ")" : "fputs(" + s + ", stdout)";
        }
        line("if (" + io + " < 0) " + trap(t, "R104", "stdout write failed"));
        return {Type::unit, ""};
    }
    if (name == "assert") {
        arity(n, 1);
        auto ok = expect(a[0], Type::boolean);
        line("if (!" + ok + ") " + trap(t, "R105", "assertion failed"));
        return {Type::unit, ""};
    }
    if (name == "argc") {
        arity(n, 0);
        uses.insert("args");
        return temp(Type::number, "(uint64_t)(rj_argc > 0 ? rj_argc - 1 : 0)");
    }
    if (name == "arg") {
        arity(n, 1);
        uses.insert("args");
        auto i = expect(a[0], Type::number);
        return temp(Type::str, "(rj_argc > 0 && " + i + " < (uint64_t)(rj_argc - 1)) ? rj_argv[" +
                               i + " + 1] : \"\"");
    }
    if (name == "to_i64" || name == "to_u64") {
        arity(n, 1);
        bool to_signed = name == "to_i64";
        auto x = expect(a[0], to_signed ? Type::number : Type::integer);
        line("if (" + x + (to_signed ? " > INT64_MAX" : " < 0") + ") " +
             trap(t, "R110", "integer conversion out of range"));
        return temp(to_signed ? Type::integer : Type::number,
                    string(to_signed ? "(int64_t)" : "(uint64_t)") + x);
    }
    if (name == "parse_u64" || name == "parse_i64") {
        arity(n, 1);
        uses.insert("parse");
        auto s = expect(a[0], Type::str);
        if (name == "parse_i64") {
            uses.insert("parse_i64");
            return temp(Type::integer, "rj_signed(" + s + ", " + site(t) + ")");
        }
        return temp(Type::number, "rj_parse(" + s + ", " + site(t) + ")");
    }
    if (name == "len") {
        arity(n, 1);
        if (a[0].op == Op::value && a[0].tok.kind == Kind::word &&
            a[0].tok.text != "true" && a[0].tok.text != "false") {
            auto b = lookup(a[0].tok);
            if (b.count) return {Type::number, "UINT64_C(" + to_string(b.count) + ")"};
        }
        auto s = expect(a[0], Type::str);
        uses.insert("strings");
        return temp(Type::number, "(uint64_t)strlen(" + s + ")");
    }
    if (name == "read_into" || name == "write_from") {
        bool input = name == "read_into";
        arity(n, input ? 1 : 2);
        if (a[0].op != Op::value || a[0].tok.kind != Kind::word)
            fail(a[0].tok.at, "E326", "expected the name of a bytes buffer");
        auto b = lookup(a[0].tok);
        if (b.value.type != Type::bytes)
            fail(a[0].tok.at, "E326", "expected a bytes buffer");
        auto cap = to_string(b.count);
        if (input) {
            uses.insert("input");
            auto count = temp(Type::number, "fread(" + b.value.code + ", 1, " + cap + ", stdin)");
            line("if (ferror(stdin)) " + trap(t, "R109", "stdin read failed"));
            return count;
        }
        uses.insert("output");
        uses.insert("bytes");
        auto size = expect(a[1], Type::number);
        line("if (" + size + " > " + cap + ") " + trap(t, "R101", "output exceeds buffer length"));
        line("if (fwrite(" + b.value.code + ", 1, (size_t)" + size + ", stdout) != " + size +
             ") " + trap(t, "R104", "stdout write failed"));
        return {Type::unit, ""};
    }
    if (name == "read_byte") {
        arity(n, 0);
        uses.insert("read");
        uses.insert("input");
        return temp(Type::number, "rj_read(" + site(t) + ")");
    }
    if (name == "write_byte") {
        arity(n, 1);
        uses.insert("output");
        uses.insert("bytes");
        auto b = expect(a[0], Type::number);
        line("if (" + b + " > 255) " + trap(t, "R106", "byte must fit in 0..255"));
        uses.insert("put");
        line("if (RJ_PUT((int)" + b + ") == EOF) " + trap(t, "R104", "stdout write failed"));
        return {Type::unit, ""};
    }
    if (name == "send" || name == "try_send" || name == "pending" || name == "discard" ||
        name == "step" || name == "drain") return agent_call(n);
    auto it = names.find(name);
    if (it == names.end()) fail(t.at, "E321", "unknown function '" + name + "'");
    auto &d = *it->second;
    if (d.main()) fail(t.at, "E322", "main cannot be called");
    if (d.agent()) fail(t.at, "E322", "use send(" + name + ", value) for an agent");
    arity(n, d.params.size());
    calls[current->name.text].push_back(t);
    string args;
    for (size_t i = 0; i < a.size(); ++i) {
        if (i) args += ", ";
        args += expect(a[i], d.params[i].type);
    }
    return temp(d.result, "f_" + name + "(" + args + ")");
}

Value Lower::agent_call(const Node &n) {
    auto &t = n.tok;
    auto &name = t.text;
    bool send = name == "send" || name == "try_send";
    if (!current->main() && !(send && current->agent()))
        fail(t.at, "E323", name + " is restricted to main" + (send ? " or an agent" : ""));
    if (!has_agents) fail(t.at, "E324", "declare an agent before using messaging");
    if (name == "step") {
        arity(n, 0);
        uses.insert("partial");
        return temp(Type::boolean, agents.empty() ? "false" : "rj_step()");
    }
    if (name == "drain") {
        arity(n, 1);
        auto limit = expect(n.args[0], Type::number);
        if (agents.size() == 1 && (n.args[0].tok.kind != Kind::number ||
                                   number(n.args[0].tok) < agents[0]->capacity))
            uses.insert("partial");
        return temp(Type::boolean, agents.empty() ? "true" : "rj_drain(" + limit + ")");
    }
    arity(n, send ? 2 : 1);
    auto &target = n.args[0];
    auto &id = target.tok.text;
    auto found = names.find(id);
    if (target.op != Op::value || found == names.end() || !found->second->agent())
        fail(target.tok.at, "E325", "expected an agent name");
    if (name == "pending") return temp(Type::number, "q_" + id + ".used");
    if (name == "discard") {
        uses.insert("discard");
        return temp(Type::unit, "drop_" + id + "()");
    }
    auto v = expect(n.args[1], found->second->params[0].type);
    if (live.count(current->name.text)) {
        if (current->agent()) forwards = true;
        auto &bound = max_payload[id];
        auto limit = unsigned_bound(n.args[1]);
        if (limit > bound) bound = limit;
    }
    string push = "push_" + id + "(" + v + ")";
    if (name == "try_send") return temp(Type::boolean, push);
    line("if (!" + push + ") " + trap(t, "R107", "mailbox full, use try_send or drain"));
    return {Type::unit, ""};
}
}
