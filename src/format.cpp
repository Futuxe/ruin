#include "syntax.hpp"

namespace rj {
// Format the original token stream so comments, escapes and parentheses survive.
string format(const vector<Token> &tokens) {
    string out, prev;
    int indent = 0;
    int line = -1;
    bool pending = false, prefix_minus = false, operand = false;
    auto newline = [&] {
        if (!out.empty() && out.back() != '\n') out += '\n';
    };
    for (auto &t : tokens) {
        if (t.kind == Kind::end) break;
        const string &s = t.text;
        bool comment = t.kind == Kind::comment;
        bool trailing = comment && line == t.at.line;
        if (s == "}") --indent;
        if (!trailing && ((pending && s != "else") || s == "}" || comment)) newline();
        if (!out.empty() && out.back() == '\n') {
            if (!indent && (s == "struct" || s == "fn" || s == "agent" || (s == "extern" && prev == "}")) && (prev == "}" || prev == ";")) out += '\n';
            out.append(indent * 4, ' ');
        } else if (!out.empty()) {
            bool tight = s == ";" || s == "," || s == ":" || s == ")" ||
                         s == "]" || s == "[" || s == "." || prev == "." || s == ".." || prev == ".." || prefix_minus || prev == "(" || prev == "[" || prev == "!";
            if (s == "(" && prev != "if" && prev != "while" && prev != "return" && prev != "in" &&
                !prev.empty() && (prev[0] == '_' || (prev[0] >= 'a' && prev[0] <= 'z') ||
                                  (prev[0] >= 'A' && prev[0] <= 'Z'))) tight = true;
            if (!tight || comment) out += ' ';
        }
        out += s;
        if (s == "{") ++indent;
        if (comment) newline();
        pending = s == "{" || s == "}" || s == ";";
        if (!comment) {
            prefix_minus = s == "-" && !operand;
            operand = s == ")" || s == "]" || t.kind == Kind::literal || t.kind == Kind::number ||
                      t.kind == Kind::signed_number || (t.kind == Kind::word && s != "return" &&
                      s != "in" && s != "if" && s != "while");
        }
        prev = s;
        line = t.at.line;
    }
    newline();
    return out;
}
}
