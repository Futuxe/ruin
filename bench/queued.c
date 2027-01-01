#include "fold.h"

static uint64_t ring[64];
static unsigned head, used;

static void send(uint64_t n) {
    if (used == 64) exit(4);
    ring[(head + used) % 64] = n;
    ++used;
}

static void drain(unsigned limit) {
    while (limit && used) {
        uint64_t n = ring[head];
        head = (head + 1) % 64;
        --used;
        fold(n);
        --limit;
    }
    if (used) exit(4);
}

int main(int argc, char **argv) {
    uint64_t n = count(argc > 1 ? argv[1] : "");
    while (n) {
        send(--n);
        if (n % 64 == 0) drain(64);
    }
    if (used) return 4;
    return fflush(stdout) == 0 ? 0 : 4;
}
