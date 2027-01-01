#include "syntax.hpp"
#include <fstream>
#include <set>

namespace rj {
string read_file(const fs::path &file) {
    if (!fs::is_regular_file(file)) throw std::runtime_error("cannot read " + file.string());
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + file.string());
    string s;
    char chunk[8192];
    while (in.read(chunk, sizeof chunk) || in.gcount()) {
        s.append(chunk, in.gcount());
        if (s.size() > 8 * 1024 * 1024) throw std::runtime_error("input exceeds 8 MiB");
    }
    if (in.bad()) throw std::runtime_error("read failed for " + file.string());
    return s;
}

namespace {
class Loader {
    vector<string> &files;
    vector<Decl> program;
    fs::path root, display_root;
    std::set<fs::path> active, complete;
    size_t bytes = 0, tokens = 0;

    fs::path resolve(const fs::path &parent, const Token &t) {
        auto raw = unquote(t);
        fs::path rel(raw);
        if (rel.has_root_path() || rel.extension() != ".rj" ||
            raw.find_first_of("\\:\r\n\t") != string::npos)
            fail(t.at, "E210", "import a relative .rj path using forward slashes");
        std::error_code ec;
        auto target = fs::canonical(parent / rel, ec);
        if (ec || !fs::is_regular_file(target, ec))
            fail(t.at, "E211", "cannot open imported file '" + raw + "'");
        auto inside = target.lexically_relative(root);
        if (inside.empty() || *inside.begin() == "..")
            fail(t.at, "E212", "import escapes the entry file directory");
        return target;
    }

    void visit(const fs::path &path, Site from) {
        if (complete.count(path)) return;
        if (active.count(path))
            fail(from, "E213", "circular import of '" + path.filename().string() + "'");
        if (active.size() >= 32 || files.size() >= 256)
            fail(from, "E214", "project exceeds 32 import levels or 256 files");
        size_t id = files.size();
        files.push_back(id ? (display_root / path.lexically_relative(root)).string() : path.string());
        vector<Token> imports;
        {
            auto source = read_file(path);
            bytes += source.size();
            if (bytes > 8 * 1024 * 1024) fail(from, "E214", "project exceeds 8 MiB");
            auto input = lex(source, id);
            tokens += input.size() - 1;
            if (tokens > 250000) fail(from, "E214", "project exceeds 250000 tokens");
            auto decls = parse(std::move(input), imports);
            for (auto &d : decls) {
                if (id && d.main()) fail(d.name.at, "E215", "only the entry file can define main");
                program.push_back(std::move(d));
            }
        }
        auto key = path;
        if (!id && !imports.empty()) {
            key = fs::canonical(path);
            root = key.parent_path();
            display_root = path.parent_path();
        }
        active.insert(key);
        for (auto &t : imports) visit(resolve(key.parent_path(), t), t.at);
        active.erase(key);
        complete.insert(key);
    }

public:
    explicit Loader(vector<string> &paths) : files(paths) {}
    vector<Decl> load(const string &entry) {
        visit(entry, {});
        return std::move(program);
    }
};
}

vector<Decl> load_program(const string &entry, vector<string> &files) {
    return Loader(files).load(entry);
}
}
