#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>

static uint64_t sum = 1;
static void fold(uint64_t n) {
    sum = sum * 1664525 + n;
    if (!n && printf("%" PRIu64 "\n", sum) < 0) exit(4);
}

static uint64_t count(const char *s) {
    uint64_t v = 0;
    if (!*s) exit(4);
    while (*s) {
        unsigned digit = (unsigned char)*s++ - (unsigned)'0';
        if (digit > 9 || v > (UINT64_MAX - digit) / 10) exit(4);
        v = v * 10 + digit;
    }
    return v;
}
