#include "ruin.hpp"
#include <fstream>
#include <iostream>
#include <cstdlib>
#include <random>

namespace rj {
static string read(const fs::path &file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + file.string());
    return string(std::istreambuf_iterator<char>(in), {});
}
static void write(const fs::path &file, const string &data) {
    std::ofstream out(file, std::ios::binary);
    out << data;
    out.close();
    if (!out) throw std::runtime_error("cannot write " + file.string());
}
struct Temporary {
    fs::path path;
    explicit Temporary(const fs::path &base) {
        std::random_device random;
        for (int i = 0; i < 10; ++i) {
            path = base / ("ruin-" + to_string(random()) + "-" + to_string(random()));
            if (fs::create_directory(path)) return;
        }
        throw std::runtime_error("cannot reserve temporary directory");
    }
    ~Temporary() { std::error_code ec; fs::remove_all(path, ec); }
};

static int driver(const string &cmd, const string &file) {
    string code = compile(lex(read(file)), file, false);
    if (cmd == "check") return 0;
    Temporary temp(fs::temp_directory_path());
    auto source = temp.path / "program.c";
    auto bin = temp.path / ("program" + suffix());
    write(source, code);
    const char *cc = std::getenv("CC");
    if (launch({cc ? cc : "cc", "-std=c11", "-O2", source.string(), "-o", bin.string()}))
        return 3;
    return launch({bin.string()});
}
}

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    try {
        return rj::driver(argv[1], argv[2]);
    } catch (rj::Error &e) {
        std::cerr << argv[2] << ":" << e.at.line << ":" << e.at.column << ": " << e.message << "\n";
        return e.status;
    } catch (std::exception &e) {
        std::cerr << e.what() << "\n";
        return 3;
    }
}
