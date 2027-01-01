#include "syntax.hpp"
#include <charconv>
#include <fstream>
#include <iostream>
#include <random>

namespace rj {
static constexpr const char *usage = R"(Ruin 0.5.0
  ruin check FILE.rj [--resources] [--json]
  ruin build FILE.rj [-o PATH] [--size | --speed] [--force] [--emit-c] [--json]
  ruin run FILE.rj [--size | --speed] [--json] [-- ARGS...]
  ruin fmt FILE.rj [--check | --write] [--json]
  ruin --help | --version
check, build and run accept --max-buffer-bytes N and --max-list-bytes N.
build --incremental --force accepts one build request per stdin line.
build and run accept --reuse-workers for repeated parallel_map calls.
Native builds accept repeated --native FILE.c, --include DIR, --lib-dir DIR and --link NAME.
Diagnostics go to stderr. CC selects one C11 compiler executable.
)";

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
                restrict_temp(path);
                return;
            }
        }
        throw std::runtime_error("cannot reserve temporary directory");
    }
    ~Temporary() { std::error_code ec; fs::remove_all(path, ec); }
};

struct Options {
    string cmd, file, output;
    vector<string> args, files, native, includes, libraries;
    bool reuse = false, machine = false, size = false, speed = false, emit = false, force = false;
    bool incremental = false, check = false, replace = false, resources = false;
    uint64_t budget = UINT64_MAX, list_budget = UINT64_MAX;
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
        if ((s == "--native" || s == "--include" || s == "--lib-dir" || s == "--link") &&
            (o.cmd == "build" || o.cmd == "run")) {
            if (++i == argc || !*argv[i]) invalid("expected an argument for " + s);
            string value = argv[i];
            if (s == "--link") {
                if (value.front() == '-' || value.find_first_not_of(
                    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_+.-") != string::npos)
                    invalid("expected a library name such as sqlite3");
                o.libraries.push_back("-l" + value);
            } else {
                auto path = fs::absolute(value);
                if (s == "--native") {
                    if (path.extension() != ".c" || !fs::is_regular_file(path))
                        invalid("expected an existing .c adapter after --native");
                    o.native.push_back(path.string());
                } else {
                    if (!fs::is_directory(path)) invalid("expected a directory for " + s);
                    if (s == "--include") o.includes.push_back("-I" + path.string());
                    else o.libraries.push_back("-L" + path.string());
                }
            }
        }
        else if (s == "--resources" && o.cmd == "check") o.resources = true;
        else if ((s == "--max-buffer-bytes" || s == "--max-list-bytes") && o.cmd != "fmt") {
            if (++i == argc) invalid("expected a byte count after " + s);
            string value = argv[i];
            auto end = value.data() + value.size();
            auto parsed = std::from_chars(value.data(), end, s == "--max-list-bytes" ? o.list_budget : o.budget);
            if (parsed.ec != std::errc{} || parsed.ptr != end)
                invalid("expected an unsigned byte count");
        }
        else if (s == "--reuse-workers" && (o.cmd == "build" || o.cmd == "run")) o.reuse = true;
        else if (s == "--size" && (o.cmd == "build" || o.cmd == "run")) o.size = true;
        else if (s == "--speed" && (o.cmd == "build" || o.cmd == "run")) o.speed = true;
        else if (s == "--check" && o.cmd == "fmt") o.check = true;
        else if (s == "--write" && o.cmd == "fmt") o.replace = true;
        else if (s == "--incremental" && o.cmd == "build") o.incremental = true;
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
    if (o.size && o.speed) invalid("choose --size or --speed");
    if (o.incremental && (!o.force || o.emit || !o.native.empty() || !o.includes.empty() || !o.libraries.empty()))
        invalid("--incremental requires --force and a build without --emit-c or native options");
    if (o.emit && (!o.native.empty() || !o.includes.empty() || !o.libraries.empty()))
        invalid("native adapter and library options require a native build");
    if (o.emit && o.size) invalid("--size applies only to native builds");
    if (o.emit && o.force && o.output.empty()) invalid("--force requires an output file");
}

static void format_source(const Options &o, const string &source, Tokens tokens) {
    check_syntax(tokens);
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

struct Session {
    Project previous;
    std::unique_ptr<Temporary> cache;
    string code;
    bool threaded = false;
    struct Stats { size_t parsed = 0, reused = 0; bool backend = false; } stats;
};

static int driver(Options &o, Session *session = nullptr) {
    if (o.cmd == "fmt") {
        auto source = read_file(o.file);
        format_source(o, source, lex(source));
        return 0;
    }
    auto project = load_program(o.file, o.files, session ? &session->previous : nullptr);
    if (session) {
        session->stats.reused = project.reused;
        session->stats.parsed = project.modules.size() - project.reused;
        session->previous = std::move(project);
    }
    const auto &program = session ? session->previous.declarations : project.declarations;
    auto result = compile(program, o.files, o.machine, o.cmd == "check", o.speed, o.reuse);
    if (result.buffer_bytes > o.budget)
        fail({}, "E330", "declared buffer bound " + to_string(result.buffer_bytes) +
             " bytes exceeds limit " + to_string(o.budget));
    if (result.list_bytes > o.list_budget)
        fail({}, "E337", "declared list bound " + to_string(result.list_bytes) +
             " bytes exceeds limit " + to_string(o.list_budget));
    if (o.resources) {
        std::cout << "{\"files\":" << o.files.size() << ",\"declarations\":" << program.size()
                  << ",\"reachable\":" << result.reachable << ",\"agents\":" << result.agents
                  << ",\"message_slots\":" << result.message_slots
                  << ",\"payload_bytes\":" << result.payload_bytes
                  << ",\"buffer_bytes\":" << result.buffer_bytes;
        if (result.list_bytes) std::cout << ",\"list_bytes\":" << result.list_bytes;
        std::cout << "}\n";
    }
    if (o.cmd == "check") return 0;
    if (!o.emit && !result.native_prototypes.empty() && o.native.empty())
        invalid("this program requires a trusted C adapter, supply --native FILE.c");
    const auto &code = result.code;
    if (o.emit && o.output.empty()) { std::cout << code; return 0; }

    bool run = o.cmd == "run";
    fs::path output = o.output.empty() ? fs::path(o.file).stem().string() + suffix() : o.output;
    if (!run) {
        output = fs::absolute(output);
        // Reject colliding user input even on targets that append .exe.
        for (auto &adapter : o.native)
            if (fs::exists(output) && fs::equivalent(output, adapter))
                invalid("refusing to overwrite a native adapter");
        if (!o.emit && !suffix().empty() && output.extension() != suffix()) output += suffix();
        if (output.extension() == ".rj" || fs::is_symlink(output) ||
            (fs::exists(output) && (fs::equivalent(output, o.file) || !fs::is_regular_file(output))))
            invalid("refusing to overwrite source, symlink or special file");
        if (fs::exists(output) && !o.force)
            invalid("output exists, choose another -o path or use --force");
    }
    Temporary temp(run ? fs::temp_directory_path() : output.parent_path());
    auto cfile = temp.path / "program.c";
    auto bin = temp.path / ("program" + suffix());
    bool hit = session && session->cache && session->threaded == result.threaded &&
               session->code == code;
    if (hit) fs::copy_file(session->cache->path / bin.filename(), bin);
    else write(cfile, code);
    if (!o.emit && !hit) {
        auto log = temp.path / "errors.txt";
        auto args = backend_args(o.size, o.speed);
#ifndef _WIN32
        if (result.threaded) args.push_back("-pthread");
#endif
        if (!o.native.empty()) {
            // Give each translation unit the same prototypes. The generated
            // program also carries its declarations for standalone --emit-c.
            auto header = temp.path / "ruin_native.h";
            write(header, "#if defined(__linux__) && !defined(_POSIX_C_SOURCE)\n"
                          "#define _POSIX_C_SOURCE 200809L\n#endif\n"
                          "#include <stdint.h>\n#include <stdbool.h>\n" + result.native_prototypes);
            args.insert(args.end(), {"-include", header.string()});
            args.insert(args.end(), o.includes.begin(), o.includes.end());
        }
        args.push_back(cfile.string());
        args.insert(args.end(), o.native.begin(), o.native.end());
        args.insert(args.end(), o.libraries.begin(), o.libraries.end());
        args.insert(args.end(), {"-o", bin.string()});
        if (session) session->stats.backend = true;
        if (launch(args, log))
            throw Error{{}, "E002", args[0] + " failed: " + read_file(log), 3};
        if (session) {
            // Keep a separate copy. A user edit to the published binary must
            // never change the artifact returned by a later cache hit.
            auto next = std::make_unique<Temporary>(output.parent_path());
            fs::copy_file(bin, next->path / bin.filename());
            session->code = std::move(result.code);
            session->threaded = result.threaded;
            session->cache = std::move(next);
        }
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
    string file = e.at.file < o.files.size() ? o.files[e.at.file] : (o.file.empty() ? "ruin" : o.file);
    if (o.machine)
        std::cerr << "{\"severity\":\"error\",\"file\":" << json(file)
                  << ",\"line\":" << e.at.line << ",\"column\":" << e.at.column
                  << ",\"code\":" << json(e.code) << ",\"message\":" << json(e.message) << "}\n";
    else
        std::cerr << file << ":" << e.at.line << ":" << e.at.column
                  << ": error[" << e.code << "]: " << e.message << "\n";
    return e.status;
}

static int incremental(Options &o) {
    Session session;
    int status = 0;
    // Bound the request buffer even for a malformed input stream.
    while (std::cin.peek() != std::char_traits<char>::eof()) {
        string line;
        char c;
        while (std::cin.get(c) && c != '\n')
            if (line.size() < 7) line += c;
        o.files.clear();
        session.stats = {};
        try {
            if (line != "build" && line != "build\r") invalid("expected 'build' on stdin");
            status = driver(o, &session);
        } catch (const Error &e) {
            status = diagnose(o, e);
        } catch (const std::exception &e) {
            status = diagnose(o, {{}, "E003", e.what(), 3});
        }
        std::cout << "{\"status\":" << status << ",\"parsed\":" << session.stats.parsed
                  << ",\"reused\":" << session.stats.reused << ",\"backend\":"
                  << (session.stats.backend ? "true" : "false") << "}\n" << std::flush;
        if (!std::cout) throw std::runtime_error("cannot send build response");
    }
    if (std::cin.bad()) throw std::runtime_error("cannot read build requests");
    return status;
}
}

int main(int argc, char **argv) {
    if (argc == 2 && std::string(argv[1]) == "--help") { std::cout << rj::usage; return 0; }
    if (argc == 2 && std::string(argv[1]) == "--version") { std::cout << "ruin 0.5.0\n"; return 0; }
    rj::Options options;
    try {
        rj::parse_args(options, argc, argv);
        if (options.incremental) return rj::incremental(options);
        return rj::driver(options);
    } catch (const rj::Error &e) {
        return rj::diagnose(options, e);
    } catch (const std::exception &e) {
        return rj::diagnose(options, {{}, "E003", e.what(), 3});
    }
}
