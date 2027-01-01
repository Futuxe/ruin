#include "syntax.hpp"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <random>

namespace rj {
static constexpr const char *usage = R"(Ruin 0.1.0
  ruin check FILE.rj [--json]
  ruin build FILE.rj [-o PATH] [--size] [--force] [--emit-c] [--json]
  ruin run FILE.rj [--size] [--json] [-- ARGS...]
  ruin fmt FILE.rj [--check | --write] [--json]
  ruin --help | --version
Diagnostics go to stderr. CC selects one C11 compiler executable.
)";

static string read(const fs::path &file) {
    std::ifstream in(file, std::ios::binary);
    if (!in || !fs::is_regular_file(file)) throw std::runtime_error("cannot read " + file.string());
    string s;
    char chunk[8192];
    while (in.read(chunk, sizeof chunk) || in.gcount()) {
        s.append(chunk, in.gcount());
        if (s.size() > 8 * 1024 * 1024) throw std::runtime_error("input exceeds 8 MiB");
    }
    if (in.bad()) throw std::runtime_error("read failed for " + file.string());
    return s;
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
            if (fs::create_directory(path)) {
#ifndef _WIN32
                fs::permissions(path, fs::perms::owner_all);
#endif
                return;
            }
        }
        throw std::runtime_error("cannot reserve temporary directory");
    }
    ~Temporary() { std::error_code ec; fs::remove_all(path, ec); }
};

struct Options {
    string cmd, file, output;
    vector<string> args;
    bool machine = false, size = false, emit = false, force = false;
    bool check = false, replace = false;
};

[[noreturn]] static void invalid(string message) {
    throw Error{{}, "E001", message + " (see ruin --help)", 2};
}
static void parse_args(Options &o, int argc, char **argv) {
    for (int i = 1; i < argc && string(argv[i]) != "--"; ++i)
        if (string(argv[i]) == "--json") o.machine = true;
    if (argc < 2) invalid("missing command");
    o.cmd = argv[1];
    if (o.cmd != "check" && o.cmd != "build" && o.cmd != "run" && o.cmd != "fmt")
        invalid("unknown command '" + o.cmd + "'");
    for (int i = 2; i < argc; ++i) {
        string s = argv[i];
        if (s == "--json") continue;
        if (s == "--" && o.cmd == "run") {
            o.args.assign(argv + i + 1, argv + argc);
            break;
        }
        if (s == "--size" && (o.cmd == "build" || o.cmd == "run")) o.size = true;
        else if (s == "--check" && o.cmd == "fmt") o.check = true;
        else if (s == "--write" && o.cmd == "fmt") o.replace = true;
        else if (s == "--force" && o.cmd == "build") o.force = true;
        else if (s == "--emit-c" && o.cmd == "build") o.emit = true;
        else if (s == "-o" && o.cmd == "build") {
            if (++i == argc || !o.output.empty() || !*argv[i] || argv[i][0] == '-')
                invalid("expected one output path after -o");
            o.output = argv[i];
        } else if (s.empty() || s[0] == '-') invalid("unexpected option '" + s + "'");
        else if (o.file.empty()) o.file = s;
        else invalid("expected only one source file");
    }
    if (fs::path(o.file).extension() != ".rj") invalid("expected a .rj source path");
    if (o.check && o.replace) invalid("choose --check or --write");
    if (o.emit && o.size) invalid("--size applies only to native builds");
    if (o.emit && o.force && o.output.empty()) invalid("--force requires an output file");
}

static void format_source(const Options &o, const string &source, const vector<Token> &tokens) {
    parse(tokens);
    auto output = format(tokens);
    if (o.check) {
        if (source != output) fail({}, "E400", "formatting differs, run ruin fmt --write");
    } else if (!o.replace) std::cout << output;
    else if (source != output) {
        auto path = fs::absolute(o.file);
        if (fs::is_symlink(path)) invalid("refusing to replace a symlink");
        Temporary temp(path.parent_path());
        auto tmp = temp.path / "formatted.rj";
        write(tmp, output);
        fs::permissions(tmp, fs::status(path).permissions());
        fs::rename(tmp, path);
    }
}

static int driver(const Options &o) {
    auto source = read(o.file);
    auto tokens = lex(source);
    if (o.cmd == "fmt") {
        format_source(o, source, tokens);
        return 0;
    }
    string code = compile(tokens, o.file, o.machine);
    if (o.cmd == "check") return 0;
    if (o.emit && o.output.empty()) { std::cout << code; return 0; }

    bool run = o.cmd == "run";
    fs::path output = o.output.empty() ? fs::path(o.file).stem().string() + suffix() : o.output;
    if (!o.emit && !suffix().empty() && output.extension() != suffix()) output += suffix();
    if (!run) {
        output = fs::absolute(output);
        if (output.extension() == ".rj" || fs::is_symlink(output) ||
            (fs::exists(output) && (fs::equivalent(output, o.file) || !fs::is_regular_file(output))))
            invalid("refusing to overwrite source, symlink or special file");
        if (fs::exists(output) && !o.force)
            invalid("output exists, choose another -o path or use --force");
    }
    Temporary temp(run ? fs::temp_directory_path() : output.parent_path());
    auto cfile = temp.path / "program.c";
    auto bin = temp.path / ("program" + suffix());
    write(cfile, code);
    if (!o.emit) {
        auto log = temp.path / "errors.txt";
        const char *cc = std::getenv("CC");
        string backend = cc && *cc ? cc : "cc";
        if (launch({backend, "-std=c11", o.size ? "-Os" : "-O2",
                    cfile.string(), "-o", bin.string()}, log))
            throw Error{{}, "E002", backend + " failed: " + read(log), 3};
    }
    if (run) {
        vector<string> args{bin.string()};
        args.insert(args.end(), o.args.begin(), o.args.end());
        return launch(args);
    }
    auto artifact = o.emit ? cfile : bin;
    // Publish only after a successful link. Hard-link creation fails atomically
    // if a concurrent build won the same name.
    if (o.force) fs::rename(artifact, output);
    else fs::create_hard_link(artifact, output);
    return 0;
}

static int diagnose(const Options &o, const Error &e) {
    string file = o.file.empty() ? "ruin" : o.file;
    if (o.machine)
        std::cerr << "{\"severity\":\"error\",\"file\":" << json(file)
                  << ",\"line\":" << e.at.line << ",\"column\":" << e.at.column
                  << ",\"code\":" << json(e.code) << ",\"message\":" << json(e.message) << "}\n";
    else
        std::cerr << file << ":" << e.at.line << ":" << e.at.column
                  << ": error[" << e.code << "]: " << e.message << "\n";
    return e.status;
}
}

int main(int argc, char **argv) {
    if (argc == 2 && std::string(argv[1]) == "--help") { std::cout << rj::usage; return 0; }
    if (argc == 2 && std::string(argv[1]) == "--version") { std::cout << "ruin 0.1.0\n"; return 0; }
    rj::Options options;
    try {
        rj::parse_args(options, argc, argv);
        return rj::driver(options);
    } catch (const rj::Error &e) {
        return rj::diagnose(options, e);
    } catch (const std::exception &e) {
        return rj::diagnose(options, {{}, "E003", e.what(), 3});
    }
}
