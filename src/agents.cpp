#include "lower.hpp"

namespace rj {
string scheduler(const vector<const Decl *> &agents, bool discard) {
    if (agents.empty()) return "";
    const bool multiple = agents.size() > 1;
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
        const auto &d = *agents[i];
        string id = to_string(i), name = d.name.text, cap = to_string(d.capacity);
        string q = "q_" + name, type = ctype(d.params[0].type);
        c += "static struct { unsigned first, used; " + type + " data[" + cap + "]; } " + q + ";\n";
        if (!multiple) c += "static bool rj_ready(void) { return " + q + ".used != 0; }\n";
        c += "static bool push_" + name + "(" + type + " message) {\n";
        c += "    if (" + q + ".used == " + cap + ") return false;\n";
        if (multiple) c += "    if (!" + q + ".used) rj_schedule(" + id + ");\n";
        c += "    " + q + ".data[(" + q + ".first + " + q + ".used) % " + cap + "] = message;\n";
        c += "    ++" + q + ".used;\n    return true;\n}\n";
        if (discard) {
            c += "static void drop_" + name + "(void) {\n";
            if (multiple) c += "    if (" + q + ".used) rj_remove(" + id + ");\n";
            c += "    " + q + ".first = " + q + ".used = 0;\n}\n";
        }
        // Remove the message before invoking user code, so even capacity-one
        // mailboxes can accept a self-send. Rotate any backlog before new work.
        if (multiple) dispatch += "    case " + id + ": {\n";
        dispatch += "        " + type + " message = " + q + ".data[" + q + ".first];\n";
        dispatch += "        " + q + ".first = (" + q + ".first + 1) % " + cap + ";\n";
        dispatch += "        --" + q + ".used;\n";
        if (multiple) dispatch += "        if (" + q + ".used) rj_schedule(" + id + ");\n";
        dispatch += "        f_" + name + "(message);\n";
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
    return c + R"C(    return true;
}
static bool rj_drain(uint64_t turns) {
    while (turns && rj_step()) --turns;
    return !rj_ready();
}

)C";
}
}
