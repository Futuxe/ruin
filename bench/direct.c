#include "fold.h"

int main(int argc, char **argv) {
    uint64_t n = count(argc > 1 ? argv[1] : "");
    while (n) fold(--n);
    return fflush(stdout) == 0 ? 0 : 4;
}
