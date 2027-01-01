#include "lower.hpp"

namespace rj {
string runtime(const vector<string> &files, bool machine, const std::set<string> &uses) {
    string c;
    // Ruin executes all stream operations on one thread. Use the same libc
    // buffers without a per-byte lock where POSIX unlocked I/O is available.
    bool single = uses.count("read") || uses.count("put");
    if (single) c += R"C(#if defined(__linux__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
)C";
    c += R"C(#include <stdint.h>
#include <stdbool.h>
)C";
    if (uses.count("output")) c += "#include <inttypes.h>\n";
    if (uses.count("strings")) c += "#include <string.h>\n";
    if (uses.count("error")) c += "#include <stdio.h>\n#include <stdlib.h>\n";
    c += "\n";
    if (uses.count("args")) c += "static int rj_argc;\nstatic char **rj_argv;\n";
    if (uses.count("error")) {
        for (size_t i = 0; i < files.size(); ++i)
            c += "#define RJ_FILE_" + to_string(i) + " " + cstr(machine ? json(files[i]) : files[i]) + "\n";
        c += "static _Noreturn void rj_error(const char *file, int l, int col, const char *id, const char *msg) {\n";
        // Only fixed compiler-owned identifiers and messages reach %s.
        if (machine)
            c += R"C(    fprintf(stderr, "{\"severity\":\"error\",\"file\":%s,\"line\":%d,\"column\":%d,\"code\":\"%s\",\"message\":\"%s\"}\n", )C";
        else
            c += "    fprintf(stderr, \"%s:%d:%d: error[%s]: %s\\n\", ";
        c += "file, l, col, id, msg);\n    exit(4);\n}\n";
    }
    if (single) c += R"C(#if defined(__linux__) && _POSIX_C_SOURCE >= 199506L
#define RJ_GET getchar_unlocked
#define RJ_PUT putchar_unlocked
#else
#define RJ_GET getchar
#define RJ_PUT putchar
#endif
)C";
    if (uses.count("input") || uses.count("bytes")) {
        c += "#ifdef _WIN32\n#include <io.h>\n#include <fcntl.h>\n#endif\n";
        c += "static void rj_binary(void) {\n#ifdef _WIN32\n";
        if (uses.count("input")) c += "    _setmode(_fileno(stdin), _O_BINARY);\n";
        if (uses.count("bytes")) c += "    _setmode(_fileno(stdout), _O_BINARY);\n";
        c += "#endif\n}\n";
    }
    if (uses.count("parse")) c += R"C(
static uint64_t rj_parse(const char *s, const char *file, int l, int col) {
    uint64_t n = 0;
    if (!*s) rj_error(file, l, col, "R108", "expected a decimal integer");
    for (; *s; ++s) {
        unsigned digit = (unsigned char)*s - (unsigned)'0';
        if (digit > 9 || n > (UINT64_MAX - digit) / 10)
            rj_error(file, l, col, "R108", "invalid or overflowing decimal integer");
        n = n * 10 + digit;
    }
    return n;
}
)C";
    if (uses.count("read")) c += R"C(
static uint64_t rj_read(const char *file, int l, int col) {
    int c = RJ_GET();
    if (c != EOF) return (uint64_t)c;
    if (ferror(stdin)) rj_error(file, l, col, "R109", "stdin read failed");
    return 256;
}
)C";
    return c;
}
}
