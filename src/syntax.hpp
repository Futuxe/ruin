#pragma once
#include "ruin.hpp"

namespace rj {
enum class Type { unit, number, boolean, str, buffer };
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
string compile(const vector<Decl> &program, const vector<string> &files, bool machine);
string format(const vector<Token> &tokens);
}
