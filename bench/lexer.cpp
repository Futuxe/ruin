// Standalone probe only. Link with src/lex.cpp, never with the Ruin driver.
// Count requests to scalar operator new during lexing, excluding source
// construction, parsing, output, C allocations and allocator overhead.
#include "../src/ruin.hpp"
#include <cstdio>
#include <cstdlib>
#include <new>

static std::size_t requests, bytes;

void *operator new(std::size_t size) {
    void *p = std::malloc(size ? size : 1);
    if (!p) throw std::bad_alloc();
    ++requests;
    bytes += size;
    return p;
}

void operator delete(void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }

int main() {
    // Match the check/build workload from changes.py.
    std::string source;
    for (int i = 0; i < 3000; ++i)
        source += "fn helper" + std::to_string(i) + "(n:u64)->u64{let x=n*3;return x+" +
                  std::to_string(i) + ";}\n";
    source += "fn main(){print(helper7(5));}\n";
    requests = bytes = 0;
    auto tokens = rj::lex(source);
    const auto count = requests, total = bytes;
    std::size_t symbols = 0;
    for (const auto &t : tokens)
        if (t.kind == rj::Kind::symbol) ++symbols;
    std::printf("{\"source_bytes\":%zu,\"tokens\":%zu,\"symbols\":%zu,"
                "\"new_calls\":%zu,\"requested_bytes\":%zu}\n",
                source.size(), tokens.size()-1, symbols, count, total);
}
