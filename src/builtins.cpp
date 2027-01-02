#include "lower.hpp"

namespace rj {
static void arity(const Node &n, size_t count) {
    if (n.args.size() != count)
        fail(n.tok.at, "E320", n.tok.text + " expects " + to_string(count) +
             " argument(s), got " + to_string(n.args.size()));
}

Binding Lower::array(const Node &n, Type type) {
    if (n.op != Op::value || n.tok.kind != Kind::word || n.tok.text == "true" || n.tok.text == "false")
        fail(n.tok.at, "E326", "expected the name of a " + type_name(type) + " array");
    auto b = lookup(n.tok);
    if (b.value.type != type)
        fail(n.tok.at, "E326", "expected a " + type_name(type) + " array");
    return b;
}

Value Lower::call(const Node &n) {
    auto &t = n.tok;
    auto &name = t.text;
    auto &a = n.args;
    if (name == "parallel_map") return parallel_map(n);
    if (name == "try_push" || name == "push" || name == "clear" ||
        name == "drop_last" || name == "try_reserve" || name == "reserved") return list_call(n);
    if (name == "print" || name == "write") {
        arity(n, 1);
        uses.insert("output");
        auto v = expr(a[0]);
        if (v.type == Type::record) fail(t.at, "E304", "print individual fields");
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
    if (name == "fail") {
        arity(n, 1);
        if (a[0].op != Op::value || a[0].tok.kind != Kind::literal)
            fail(a[0].tok.at, "E332", "fail expects a diagnostic string literal");
        auto message = unquote(a[0].tok);
        if (machine_errors) {
            auto escaped = json(message);
            message = escaped.substr(1, escaped.size() - 2);
        }
        line(trap(t, "R111", message));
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
            if (b.value.type == Type::sequence) return temp(Type::number, b.count);
            if (!b.count.empty()) return {Type::number, b.count};
        }
        auto s = expect(a[0], Type::str);
        uses.insert("strings");
        return temp(Type::number, "(uint64_t)strlen(" + s + ")");
    }
    if (name == "invert_bytes" || name == "lower_ascii" || name == "mix_pcm16") {
        bool mix = name == "mix_pcm16";
        arity(n, mix ? 3 : 2);
        auto dst = array(a[0], Type::bytes);
        auto src = mix ? array(a[1], Type::bytes) : dst;
        auto size = expect(a.back(), Type::number);
        string bounds = size + " > " + dst.count;
        if (mix) bounds += " || " + size + " > " + src.count;
        line("if (" + bounds + ") " + trap(t, "R101", "media operation exceeds byte array"));
        if (mix) line("if (" + size + " % 2) " + trap(t, "R116", "PCM16 needs an even byte count"));
        uses.insert(name);
        line("rj_" + name + "(" + dst.value.code + ", " + (mix ? src.value.code + ", " : "") + size + ");");
        return {Type::unit, ""};
    }
    if (name == "copy_bytes" || name == "fill_bytes" || name == "put_str" || name == "find_byte") {
        uses.insert("strings");
        arity(n, name == "copy_bytes" ? 5 : name == "fill_bytes" ? 4 : 3);
        auto dst = array(a[0], Type::bytes);
        auto offset = expect(a[1], Type::number);
        auto span = [&](const Binding &b, const string &start, const string &count) {
            line("if (" + start + " > " + b.count + " || " + count + " > " +
                 b.count + " - " + start + ") " + trap(t, "R101", "byte range out of bounds"));
        };
        auto ptr = dst.value.code + " + " + offset;
        if (name == "copy_bytes") {
            auto src = array(a[2], Type::bytes);
            auto first = expect(a[3], Type::number);
            auto count = expect(a[4], Type::number);
            span(dst, offset, count);
            span(src, first, count);
            line("memmove(" + ptr + ", " + src.value.code + " + " + first + ", (size_t)" + count + ");");
        } else if (name == "put_str") {
            auto text = expect(a[2], Type::str);
            auto count = temp(Type::number, "(uint64_t)strlen(" + text + ")");
            span(dst, offset, count.code);
            line("memcpy(" + ptr + ", " + text + ", (size_t)" + count.code + ");");
            return count;
        } else {
            auto count = name == "find_byte" ? offset : expect(a[2], Type::number);
            auto value = expect(a.back(), Type::number);
            span(dst, name == "find_byte" ? "0" : offset, count);
            line("if (" + value + " > 255) " + trap(t, "R106", "byte must fit in 0..255"));
            if (name == "find_byte") {
                string found = "t" + to_string(++serial);
                line("const uint8_t *" + found + " = memchr(" + dst.value.code + ", (int)" +
                     value + ", (size_t)" + count + ");");
                return temp(Type::number, found + " ? (uint64_t)(" + found + " - " +
                            dst.value.code + ") : " + count);
            }
            line("memset(" + ptr + ", (int)" + value + ", (size_t)" + count + ");");
        }
        return {Type::unit, ""};
    }
    if (name == "read_into" || name == "write_from") {
        bool input = name == "read_into";
        arity(n, input ? 1 : 2);
        auto b = array(a[0], Type::bytes);
        auto cap = b.count;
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
    if (!d.record) usage[current->name.text].calls.push_back(t);
    string args;
    for (size_t i = 0; i < a.size(); ++i) {
        if (i) args += ", ";
        auto type = d.params[i].type;
        if (array_type(type)) {
            auto b = array(a[i], type);
            args += b.value.code + ", " + b.count;
        } else args += expect(a[i], type);
    }
    if (d.record) return temp(d.result, "(" + ctype(d.result) + "){" + args + "}");
    return temp(d.result, (d.external ? "rj_native_" : "f_") + name + "(" + args + ")");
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
        auto limit = found->second->params[0].type == Type::number
                       ? unsigned_bound(n.args[1]) : UINT64_MAX;
        if (limit > bound) bound = limit;
    }
    string push = "push_" + id + "(" + v + ")";
    if (name == "try_send") return temp(Type::boolean, push);
    line("if (!" + push + ") " + trap(t, "R107", "mailbox full, use try_send or drain"));
    return {Type::unit, ""};
}
}
