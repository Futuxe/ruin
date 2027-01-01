#include "../fold.h"

int main(int argc, char **argv) {
    uint64_t n = count(argc > 1 ? argv[1] : "");
    uint64_t result = 1;
    while (n > 0) {
        n -= 1;
        result = (result * 1664525 + n) % 1000000007;
    }
    if (printf("%" PRIu64 "\n", result) < 0) return 4;
    return fflush(stdout) == 0 ? 0 : 4;
}
