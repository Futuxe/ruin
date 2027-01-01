#include "lower.hpp"

namespace rj {
string scheduler(const vector<Mailbox> &agents, bool discard, bool forwards, bool partial) {
    if (agents.empty()) return "";
    const bool multiple = agents.size() > 1;
    // If the only drain requests cover the entire queue and handlers cannot
    // send, every batch starts at zero. No ring head or modulo is needed.
    const bool full = !multiple && !forwards && !partial;
    const auto count = to_string(agents.size());
    string c;
    if (multiple) {
        c += "#define RJ_COUNT " + count + "\n";
        c += R"C(static unsigned rj_ids[RJ_COUNT], rj_first, rj_size;
static bool rj_ready(void) { return rj_size != 0; }
static void rj_schedule(unsigned id) {
    rj_ids[(rj_first + rj_size) % RJ_COUNT] = id;
    ++rj_size;
}
)C";
        if (discard) c += R"C(static void rj_remove(unsigned id) {
    for (unsigned i = 0; i < rj_size; ++i) {
        if (rj_ids[(rj_first + i) % RJ_COUNT] != id) continue;
        --rj_size;
        for (; i < rj_size; ++i)
            rj_ids[(rj_first + i) % RJ_COUNT] = rj_ids[(rj_first + i + 1) % RJ_COUNT];
        return;
    }
}
)C";
    }
    string dispatch;
    for (size_t i = 0; i < agents.size(); ++i) {
        const auto &d = *agents[i].decl;
        auto width = agents[i].width;
        string id = to_string(i), name = d.name.text, cap = to_string(d.capacity);
        string q = "q_" + name, type = ctype(d.params[0].type);
        string empty = d.params[0].type == Type::record ? "(" + type + "){0}" : "0";
        string stored = d.params[0].type == Type::number ? "uint" + to_string(width * 8) + "_t" : type;
        c += "static struct { unsigned ";
        if (width && !full) c += "first, ";
        c += "used; ";
        if (width) c += stored + " data[" + cap + "]; ";
        c += "} " + q + ";\n";
        if (!multiple) c += "static bool rj_ready(void) { return " + q + ".used != 0; }\n";
        c += "static bool push_" + name + "(" + type + " message) {\n";
        c += "    if (" + q + ".used == " + cap + ") return false;\n";
        if (multiple) c += "    if (!" + q + ".used) rj_schedule(" + id + ");\n";
        if (width) {
            string pos = full ? q + ".used" : "(" + q + ".first + " + q + ".used) % " + cap;
            c += "    " + q + ".data[" + pos + "] = message;\n";
        }
        c += "    ++" + q + ".used;\n    return true;\n}\n";
        if (discard) {
            c += "static void drop_" + name + "(void) {\n";
            if (multiple) c += "    if (" + q + ".used) rj_remove(" + id + ");\n";
            if (width && !full) c += "    " + q + ".first = 0;\n";
            c += "    " + q + ".used = 0;\n}\n";
        }
        if (full) {
            c += "static bool rj_drain(uint64_t turns) {\n";
            c += "    (void)turns;\n";
            c += "    unsigned count = " + q + ".used;\n";
            c += "    " + q + ".used = 0;\n";
            string arg = width ? q + ".data[i]" : empty;
            c += "    for (unsigned i = 0; i < count; ++i) f_" + name + "(" + arg + ");\n";
            return c + "    return true;\n}\n\n";
        }
        // Remove the message before invoking user code, so even capacity-one
        // mailboxes can accept a self-send. Rotate any backlog before new work.
        if (multiple) dispatch += "    case " + id + ": {\n";
        if (width) {
            dispatch += "        " + type + " message = " + q + ".data[" + q + ".first];\n";
            dispatch += "        " + q + ".first = (" + q + ".first + 1) % " + cap + ";\n";
        }
        dispatch += "        --" + q + ".used;\n";
        if (multiple) dispatch += "        if (" + q + ".used) rj_schedule(" + id + ");\n";
        dispatch += "        f_" + name + "(" + (width ? "message" : empty) + ");\n";
        if (multiple) dispatch += "        break;\n    }\n";
    }
    c += "static bool rj_step(void) {\n    if (!rj_ready()) return false;\n";
    if (multiple) c += R"C(    unsigned id = rj_ids[rj_first];
    rj_first = (rj_first + 1) % RJ_COUNT;
    --rj_size;
    switch (id) {
)C";
    c += dispatch;
    if (multiple) c += "    }\n";
    c += "    return true;\n}\n";
    // A single non-sending handler cannot observe or modify its mailbox.
    // Hand it contiguous spans and update the ring once per span, including
    // partial drains. Self-sends and multiple agents keep the exact turn loop.
    if (!multiple && !forwards && agents[0].decl->capacity > 1) {
        const auto &d = *agents[0].decl;
        string name = d.name.text, q = "q_" + name, cap = to_string(d.capacity);
        c += "static bool rj_drain(uint64_t turns) {\n";
        c += "    unsigned left = turns < " + q + ".used ? (unsigned)turns : " + q + ".used;\n";
        c += "    " + q + ".used -= left;\n";
        if (agents[0].width) {
            c += "    while (left) {\n";
            c += "        unsigned start = " + q + ".first, take = " + cap + " - start;\n";
            c += "        if (take > left) take = left;\n";
            c += "        for (unsigned i = 0; i < take; ++i) f_" + name + "(" + q + ".data[start + i]);\n";
            c += "        left -= take;\n";
            c += "        " + q + ".first = start + take == " + cap + " ? 0 : start + take;\n";
            c += "    }\n";
        } else {
            auto type = d.params[0].type;
            string empty = type == Type::record ? "(" + ctype(type) + "){0}" : "0";
            c += "    for (unsigned i = 0; i < left; ++i) f_" + name + "(" + empty + ");\n";
        }
        return c + "    return !rj_ready();\n}\n\n";
    }
    return c + R"C(static bool rj_drain(uint64_t turns) {
    while (turns && rj_step()) --turns;
    return !rj_ready();
}

)C";
}
}
