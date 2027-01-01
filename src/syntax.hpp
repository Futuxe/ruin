#pragma once
#include "ruin.hpp"
#include <memory>
#include <utility>

namespace rj {
enum class Type { unit, number, integer, boolean, str, buffer, bytes };
string type_name(Type type);
uint64_t number(const Token &t);
string unquote(const Token &t);

enum class Op {
    value, call, index, binary, unary,
    bind, buffer, assign, store, branch, loop, range, control, result, discard
};
struct Node;
struct Blocks { vector<Node> body, other; };
struct Node {
    Token tok;
    vector<Node> args;
    // Statements with nested blocks are rare relative to leaf expressions.
    std::unique_ptr<Blocks> blocks;
    Op op;
    Type annotation = Type::unit;
    Node(Op kind, Token token) : tok(std::move(token)), op(kind) {}
};
inline bool array_type(Type t) { return t == Type::bytes || t == Type::buffer; }
struct Param { Token name; Type type; };
struct Decl {
    Token name;
    vector<Param> params{};
    Type result = Type::unit;
    uint64_t capacity = 0;
    vector<Node> states{}, body{};
    bool external = false;
    bool agent() const { return capacity != 0; }
    bool main() const { return name.text == "main"; }
};

vector<Decl> parse(const vector<Token> &tokens, vector<Token> *imports = nullptr);
vector<Decl> load_program(const string &entry, vector<string> &files);
struct Compilation {
    string code, native_prototypes;
    uint64_t buffer_bytes = 0, message_slots = 0, payload_bytes = 0;
    size_t reachable = 0, agents = 0;
};
Compilation compile(const vector<Decl> &program, const vector<string> &files, bool machine, bool check, bool speed);
string format(const vector<Token> &tokens);
}
