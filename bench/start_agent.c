#include <stdint.h>
static uint64_t slot;
static unsigned used;
int main(int argc, char **argv) {
    (void)argv;
    if (used) return 4;
    slot = argc > 0 ? (uint64_t)(argc - 1) : 0;
    ++used;
    if (used) {
        --used;
        if (slot != 0) return 4;
    }
    return used ? 4 : 0;
}
