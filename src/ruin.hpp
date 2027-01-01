#pragma once
#include <cstdint>
#include <deque>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

namespace rj {
namespace fs = std::filesystem;
using std::string;
using std::vector;
using std::to_string;

struct Site { int line = 1, column = 1; size_t file = 0; };
struct Error {
    Site at;
    string code, message;
    int status = 1;
};
[[noreturn]] inline void fail(Site at, string code, string message) {
    throw Error{at, code, message};
}

enum class Kind { word, number, signed_number, literal, symbol, comment, end };
struct Token { Kind kind; string text; Site at; };
using Tokens = std::deque<Token>;
Tokens lex(const string &source, size_t file = 0);
string cstr(const string &value);
string json(const string &value);
string read_file(const fs::path &file);
int launch(const vector<string> &args, const fs::path &log = {});
string suffix();
vector<string> backend_args(bool size, bool speed);
void restrict_temp(const fs::path &path);
}
