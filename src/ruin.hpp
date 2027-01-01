#pragma once
#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

namespace rj {
namespace fs = std::filesystem;
using std::string;
using std::vector;
using std::to_string;

struct Site { int line = 1, column = 1; };
struct Error {
    Site at;
    string code, message;
    int status = 1;
};
[[noreturn]] inline void fail(Site at, string code, string message) {
    throw Error{at, code, message};
}

enum class Kind { word, number, literal, symbol, comment, end };
struct Token { Kind kind; string text; Site at; };
vector<Token> lex(const string &source);
string cstr(const string &value);
string json(const string &value);
string compile(const vector<Token> &tokens, const string &file, bool machine);
int launch(const vector<string> &args, const fs::path &log = {});
string suffix();
vector<string> backend_args(bool size);
void restrict_temp(const fs::path &path);
}
