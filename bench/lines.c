#include <stdint.h>
#include <stdio.h>
#include <inttypes.h>

int main(void) {
    unsigned char page[16384] = {0};
    uint64_t lines = 0;
    for (;;) {
        size_t n = fread(page, 1, sizeof page, stdin);
        if (ferror(stdin)) return 4;
        if (!n) break;
        for (size_t i = 0; i < n; ++i)
            if (page[i] == 10) ++lines;
    }
    if (printf("%" PRIu64 "\n", lines) < 0) return 4;
    return fflush(stdout) == 0 ? 0 : 4;
}
