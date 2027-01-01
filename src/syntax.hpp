#pragma once
#include "ruin.hpp"

namespace rj {
enum class Type { unit, number, boolean, str, buffer, bytes };
string type_name(Type type);
uint64_t number(const Token &t);
string unquote(const Token &t);

enum class Op {
    value, call, index, binary, unary,
    bind, buffer, assign, store, branch, loop, result, discard
};
struct Node {
    Op op;
    Token tok;
    vector<Node> args{};
    vector<Node> body{}, other{};
    Type annotation = Type::unit;
};
struct Param { Token name; Type type; };
struct Decl {
    Token name;
    vector<Param> params{};
    Type result = Type::unit;
    uint64_t capacity = 0;
    vector<Node> states{}, body{};
    bool agent() const { return capacity != 0; }
    bool main() const { return name.text == "main"; }
};

vector<Decl> parse(const vector<Token> &tokens, vector<Token> *imports = nullptr);
vector<Decl> load_program(const string &entry, vector<string> &files);
struct Compilation {
    string code;
    uint64_t buffer_bytes = 0, message_slots = 0;
    size_t reachable = 0, agents = 0;
};
Compilation compile(const vector<Decl> &program, const vector<string> &files, bool machine, bool check);
string format(const vector<Token> &tokens);
}
