#pragma once
#include "ruin.hpp"
#include <memory>
#include <utility>

namespace rj {
struct Type {
    enum Tag { unit, number, integer, boolean, str, buffer, bytes, record, sequence, arena };
    Tag tag;
    string name;
    Type(Tag kind, string id = {}) : tag(kind), name(std::move(id)) {}
    bool operator==(Tag other) const { return tag == other; }
    bool operator!=(Tag other) const { return tag != other; }
    bool operator==(const Type &other) const { return tag == other.tag && name == other.name; }
    bool operator!=(const Type &other) const { return !(*this == other); }
};
string type_name(Type type);
uint64_t number(const Token &t);
string unquote(const Token &t);

enum class Op {
    value, call, index, field, list, arena, binary, unary,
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
    bool external = false, record = false;
    bool agent() const { return capacity != 0; }
    bool main() const { return name.text == "main"; }
};

vector<Decl> parse(Tokens &&tokens, vector<Token> &imports);
void check_syntax(Tokens &tokens);
// Modules own the immutable declarations. Their file indices are part of
// the cache key because diagnostic sites are embedded throughout the AST.
struct Module;
using Declarations = vector<const Decl *>;
struct Project {
    vector<std::shared_ptr<const Module>> modules;
    Declarations declarations;
    size_t reused = 0;
};
Project load_program(const string &entry, vector<string> &files, const Project *previous);
struct Compilation {
    string code, native_prototypes;
    bool threaded = false;
    uint64_t list_bytes = 0, buffer_bytes = 0, message_slots = 0, payload_bytes = 0;
    size_t reachable = 0, agents = 0;
};
Compilation compile(const Declarations &program, const vector<string> &files, bool machine, bool check, bool speed, bool reuse);
string format(const Tokens &tokens);
}
