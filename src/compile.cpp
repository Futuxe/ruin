#include "syntax.hpp"

namespace rj {
string compile(const vector<Token> &tokens, const string &, bool) {
    size_t i = 0;
    auto need = [&](string s) {
        if (tokens[i].text != s) fail(tokens[i].at, "E200", "expected '" + s + "'");
        ++i;
    };
    need("fn"); need("main"); need("("); need(")"); need("{");
    need("print"); need("(");
    auto t = tokens[i++];
    if (t.kind != Kind::literal) fail(t.at, "E201", "expected a string");
    need(")"); need(";"); need("}"); need("");
    return "#include <stdio.h>\nint main(void) { return puts(" + cstr(unquote(t)) + ") < 0; }\n";
}
}
