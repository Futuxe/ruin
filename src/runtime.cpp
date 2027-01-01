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
    if (uses.count("arena")) c += R"C(#include <stdlib.h>
struct rj_arena { unsigned char *data; size_t used, capacity; };
static void *rj_take(struct rj_arena *a, uint64_t n, size_t width, size_t alignment) {
    size_t left = a->capacity - a->used;
    size_t gap = (alignment - a->used % alignment) % alignment;
    if (gap > left || n > (left - gap) / width) return NULL;
    unsigned char *result = a->data + a->used + gap;
    a->used += gap + (size_t)n * width;
    return result;
}
)C";
    if (uses.count("list")) c += R"C(#include <stdlib.h>
struct rj_list { void *data; uint64_t len, cap; };
)C";
    if (uses.count("grow")) c += R"C(static bool rj_grow(struct rj_list *v, uint64_t need, uint64_t limit, size_t width) {
    if (need <= v->cap) return true;
    if (need > limit) return false;
    uint64_t next = v->cap > limit / 2 ? limit : v->cap * 2;
    if (next < 4) next = limit < 4 ? limit : 4;
    if (next < need) next = need;
    if (next > SIZE_MAX / width) return false;
    void *p = realloc(v->data, (size_t)next * width);
    if (!p) return false;
    v->data = p;
    v->cap = next;
    return true;
}
)C";
    if (uses.count("error")) c += "#include <stdio.h>\n#include <stdlib.h>\n";
    c += "\n";
    if (uses.count("args")) c += "static int rj_argc;\nstatic char **rj_argv;\n";
    if (uses.count("error")) {
        for (size_t i = 0; i < files.size(); ++i)
            c += "#define RJ_FILE_" + to_string(i) + " " + cstr(machine ? json(files[i]) : files[i]) + "\n";
        c += "static _Noreturn void rj_error(const char *file, int l, int col, const char *id, const char *msg) {\n";
        // Sites and messages are constants. User diagnostics are escaped during lowering.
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
    if (uses.count("decimal")) c += R"C(
// Two decimal digits per division. Negate in unsigned arithmetic for INT64_MIN.
static bool rj_decimal(uint64_t x, bool negative, bool newline) {
    static const char digits[] =
        "00010203040506070809101112131415161718192021222324"
        "25262728293031323334353637383940414243444546474849"
        "50515253545556575859606162636465666768697071727374"
        "75767778798081828384858687888990919293949596979899";
    char buf[22], *end = buf + sizeof buf, *p = end;
    if (newline) *--p = '\n';
    if (negative) x = 0 - x;
    while (x >= 100) {
        unsigned i = (unsigned)(x % 100) * 2;
        x /= 100;
        *--p = digits[i+1];
        *--p = digits[i];
    }
    *--p = digits[x*2+1];
    if (x >= 10) *--p = digits[x*2];
    if (negative) *--p = '-';
    size_t count = (size_t)(end - p);
    return fwrite(p, 1, count, stdout) == count;
}
)C";
    if (uses.count("advance")) c += R"C(
// Apply a power of (x,i) -> (a*x + b*i + c, i+d) using repeated squaring.
static uint64_t rj_advance(uint64_t steps, uint64_t x, uint64_t i, uint64_t d,
                           uint64_t a, uint64_t b, uint64_t c) {
    while (steps) {
        if (steps & 1) {
            x = a*x + b*i + c;
            i += d;
        }
        steps >>= 1;
        c = (a+1)*c + b*d;
        b *= a+1;
        a *= a;
        d += d;
    }
    return x;
}
)C";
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
    if (uses.count("add")) c += R"C(
static int64_t rj_add(int64_t a, int64_t b, const char *f, int l, int col) {
#if (defined(__GNUC__) || defined(__clang__)) && !defined(RJ_PORTABLE_MATH)
    int64_t result;
    if (!__builtin_add_overflow(a, b, &result)) return result;
#else
    if (!((b > 0 && a > INT64_MAX - b) || (b < 0 && a < INT64_MIN - b))) return a + b;
#endif
    rj_error(f, l, col, "R110", "signed integer overflow");
}
)C";
    if (uses.count("sub")) c += R"C(
static int64_t rj_sub(int64_t a, int64_t b, const char *f, int l, int col) {
#if (defined(__GNUC__) || defined(__clang__)) && !defined(RJ_PORTABLE_MATH)
    int64_t result;
    if (!__builtin_sub_overflow(a, b, &result)) return result;
#else
    if (!((b > 0 && a < INT64_MIN + b) || (b < 0 && a > INT64_MAX + b))) return a - b;
#endif
    rj_error(f, l, col, "R110", "signed integer overflow");
}
)C";
    if (uses.count("mul")) c += R"C(
static int64_t rj_mul(int64_t a, int64_t b, const char *f, int l, int col) {
#if (defined(__GNUC__) || defined(__clang__)) && !defined(RJ_PORTABLE_MATH)
    int64_t result;
    if (!__builtin_mul_overflow(a, b, &result)) return result;
#else
    if (a == 0 || b == 0) return 0;
    if (a > 0 ? (b > 0 ? a <= INT64_MAX / b : b >= INT64_MIN / a)
              : (b > 0 ? a >= INT64_MIN / b : a >= INT64_MAX / b)) return a * b;
#endif
    rj_error(f, l, col, "R110", "signed integer overflow");
}
)C";
    if (uses.count("parse_i64")) c += R"C(
static int64_t rj_signed(const char *s, const char *f, int l, int col) {
    bool negative = *s == '-';
    uint64_t magnitude = rj_parse(s + negative, f, l, col);
    if (magnitude > (uint64_t)INT64_MAX + negative)
        rj_error(f, l, col, "R108", "value outside signed integer range");
    if (magnitude > INT64_MAX) return INT64_MIN;
    return negative ? -(int64_t)magnitude : (int64_t)magnitude;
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
