#include "lower.hpp"

namespace rj {
string runtime(const string &file, bool machine, const std::set<string> &uses) {
    string c = R"C(#include <stdint.h>
#include <stdbool.h>
)C";
    if (uses.count("output")) c += "#include <inttypes.h>\n";
    if (uses.count("strings")) c += "#include <string.h>\n";
    if (uses.count("error")) c += "#include <stdio.h>\n#include <stdlib.h>\n";
    c += "\n";
    if (uses.count("args")) c += "static int rj_argc;\nstatic char **rj_argv;\n";
    if (uses.count("error")) {
        c += "static _Noreturn void rj_error(int l, int col, const char *id, const char *msg) {\n";
        // Only fixed compiler-owned identifiers and messages reach %s.
        if (machine)
            c += R"C(    fprintf(stderr, "{\"severity\":\"error\",\"file\":%s,\"line\":%d,\"column\":%d,\"code\":\"%s\",\"message\":\"%s\"}\n", )C" + cstr(json(file));
        else
            c += "    fprintf(stderr, \"%s:%d:%d: error[%s]: %s\\n\", " + cstr(file);
        c += ", l, col, id, msg);\n    exit(4);\n}\n";
    }
    if (uses.count("read") || uses.count("bytes")) {
        c += "#ifdef _WIN32\n#include <io.h>\n#include <fcntl.h>\n#endif\n";
        c += "static void rj_binary(void) {\n#ifdef _WIN32\n";
        if (uses.count("read")) c += "    _setmode(_fileno(stdin), _O_BINARY);\n";
        if (uses.count("bytes")) c += "    _setmode(_fileno(stdout), _O_BINARY);\n";
        c += "#endif\n}\n";
    }
    if (uses.count("parse")) c += R"C(
static uint64_t rj_parse(const char *s, int l, int col) {
    uint64_t n = 0;
    if (!*s) rj_error(l, col, "R108", "expected a decimal integer");
    for (; *s; ++s) {
        unsigned digit = (unsigned char)*s - (unsigned)'0';
        if (digit > 9 || n > (UINT64_MAX - digit) / 10)
            rj_error(l, col, "R108", "invalid or overflowing decimal integer");
        n = n * 10 + digit;
    }
    return n;
}
)C";
    if (uses.count("read")) c += R"C(
static uint64_t rj_read(int l, int col) {
    int c = getchar();
    if (c != EOF) return (uint64_t)c;
    if (ferror(stdin)) rj_error(l, col, "R109", "stdin read failed");
    return 256;
}
)C";
    return c;
}
}
