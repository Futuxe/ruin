#include "syntax.hpp"
#include <charconv>
#include <unordered_set>

namespace rj {
string type_name(Type t) {
    switch (t.tag) {
        case Type::number: return "u64";
        case Type::integer: return "i64";
        case Type::boolean: return "bool";
        case Type::str: return "str";
        case Type::buffer: return "buffer";
        case Type::bytes: return "bytes";
        case Type::record: return t.name;
        case Type::sequence: return "list";
        case Type::arena: return "arena";
        default: return "void";
    }
}

uint64_t number(const Token &t) {
    uint64_t value;
    auto end = t.text.data() + t.text.size();
    auto r = std::from_chars(t.text.data(), end, value);
    if (r.ec != std::errc{} || r.ptr != end)
        fail(t.at, "E202", "expected an unsigned 64-bit decimal integer");
    return value;
}

static int precedence(const string &op) {
    if (op == "||") return 1;
    if (op == "&&") return 2;
    if (op == "==" || op == "!=") return 3;
    if (op == "<" || op == ">" || op == "<=" || op == ">=") return 4;
    if (op == "+" || op == "-") return 5;
    if (op == "*" || op == "/" || op == "%") return 6;
    return 0;
}

class Parser {
    Tokens &tokens;
    bool preserve;
    size_t i = 0;
    int depth = 0, terms = 0;
    // Lexing still completes first so error ordering and token limits are
    // unchanged. Normal parsing releases whole deque blocks as the tree grows.
    // Formatting needs the original tokens, including comments, after parsing.
    void advance() {
        if (preserve) ++i;
        else tokens.pop_front();
    }
    Token take() {
        auto t = preserve ? tokens[i] : std::move(tokens[i]);
        advance();
        return t;
    }
    const Token &peek() {
        while (tokens[i].kind == Kind::comment) advance();
        return tokens[i];
    }
    bool eat(const string &s) {
        if (peek().text != s) return false;
        advance();
        return true;
    }
    void need(const string &s) {
        if (!eat(s)) fail(peek().at, "E200", "expected '" + s + "'");
    }
    Token name() {
        static const std::unordered_set<string> reserved = {
            "struct", "arena", "list", "import", "extern", "fn", "agent", "state", "capacity", "let", "var", "buffer", "bytes",
            "if", "else", "while", "for", "in", "break", "continue", "i64", "return", "true", "false", "u64", "bool", "str"
        };
        auto t = peek();
        if (t.kind != Kind::word || reserved.count(t.text))
            fail(t.at, "E201", "expected a name other than a keyword");
        advance();
        return t;
    }
    Type type() {
        if (eat("u64")) return Type::number;
        if (eat("i64")) return Type::integer;
        if (eat("bool")) return Type::boolean;
        if (eat("str")) return Type::str;
        if (peek().kind == Kind::word && peek().text != "bytes" && peek().text != "buffer")
            return {Type::record, name().text};
        fail(peek().at, "E203", "expected u64, i64, bool, str or a struct name");
    }
    Token size() {
        Token n = peek();
        if (n.kind != Kind::number || !number(n))
            fail(n.at, "E204", "expected a positive literal capacity");
        advance();
        return n;
    }
    Node primary() {
        auto t = peek();
        if (eat("(")) {
            Node n = expression();
            need(")");
            return n;
        }
        if (eat("!") || eat("-")) {
            if (t.text == "-" && (peek().kind == Kind::number || peek().kind == Kind::signed_number)) {
                t.kind = Kind::signed_number;
                t.text += take().text;
                return {Op::value, t};
            }
            Node n{Op::unary, t};
            n.args.push_back(expression(7));
            return n;
        }
        if (t.kind == Kind::literal || t.kind == Kind::number || t.kind == Kind::signed_number ||
            t.text == "true" || t.text == "false") {
            advance();
            return {Op::value, t};
        }
        if (t.kind != Kind::word) fail(t.at, "E205", "expected an expression");
        name();
        if (eat("(")) {
            Node n{Op::call, t};
            if (!eat(")")) {
                do { n.args.push_back(expression()); } while (eat(","));
                need(")");
            }
            return n;
        }
        if (eat("[")) {
            Node n{Op::index, t};
            n.args.push_back(expression());
            need("]");
            return n;
        }
        return {Op::value, t};
    }
    Node expression(int min = 1) {
        if (!depth) terms = 0;
        if (++terms > 256) fail(peek().at, "E206", "split this expression into bindings");
        if (++depth > 64) fail(peek().at, "E206", "expression nesting exceeds 64");
        Node left = primary();
        if (eat(".")) {
            Node n{Op::field, name()};
            n.args.push_back(std::move(left));
            left = std::move(n);
        }
        int count = 0;
        while (precedence(peek().text) >= min) {
            if (++count > 64) fail(peek().at, "E206", "split this operator chain");
            auto op = take();
            Node n{Op::binary, op};
            n.args.push_back(std::move(left));
            n.args.push_back(expression(precedence(op.text) + 1));
            left = std::move(n);
        }
        --depth;
        return left;
    }
    Node binding(Token keyword) {
        Node n{Op::bind, name()};
        n.args.push_back({Op::value, keyword});
        if (eat(":")) n.annotation = type();
        need("=");
        n.args.push_back(expression());
        need(";");
        return n;
    }
    Node statement(int level) {
        auto t = peek();
        if (eat("let") || eat("var")) return binding(t);
        if (eat("arena")) {
            Node n{Op::arena, name()};
            need("[");
            n.args.push_back({Op::value, size()});
            need("]"); need(";");
            return n;
        }
        if (eat("list")) {
            Node n{Op::list, name()};
            need(":");
            n.annotation = type();
            need("capacity");
            n.args.push_back({Op::value, size()});
            if (eat("in")) n.args.push_back({Op::value, name()});
            need(";");
            return n;
        }
        if (eat("buffer") || eat("bytes")) {
            Node n{Op::buffer, name()};
            n.annotation = t.text == "bytes" ? Type::bytes : Type::buffer;
            need("[");
            n.args.push_back({Op::value, size()});
            need("]"); need(";");
            return n;
        }
        if (eat("break") || eat("continue")) {
            need(";");
            return {Op::control, t};
        }
        if (eat("for")) {
            Node n{Op::range, name()};
            need("in");
            n.args.push_back(expression());
            need("..");
            n.args.push_back(expression());
            need("{");
            n.blocks = std::make_unique<Blocks>();
            n.blocks->body = block(level + 1);
            return n;
        }
        if (eat("if") || eat("while")) {
            Node n{t.text == "if" ? Op::branch : Op::loop, t};
            n.args.push_back(expression());
            need("{");
            n.blocks = std::make_unique<Blocks>();
            n.blocks->body = block(level + 1);
            if (n.op == Op::branch && eat("else")) {
                need("{");
                n.blocks->other = block(level + 1);
            }
            return n;
        }
        if (eat("return")) {
            Node n{Op::result, t};
            if (!eat(";")) { n.args.push_back(expression()); need(";"); }
            return n;
        }
        Node n = expression();
        if (eat("=")) {
            if (n.op == Op::index) n.op = Op::store;
            else if (n.op == Op::value && n.tok.kind == Kind::word) n.op = Op::assign;
            else fail(t.at, "E207", "expected a variable or buffer element on the left");
            n.args.push_back(expression());
        } else {
            if (n.op != Op::call) fail(t.at, "E208", "expected assignment or call");
            n.op = Op::discard;
        }
        need(";");
        return n;
    }
    vector<Node> block(int level) {
        if (level > 48) fail(peek().at, "E206", "block nesting exceeds 48");
        vector<Node> nodes;
        while (!eat("}")) {
            if (peek().kind == Kind::end) fail(peek().at, "E200", "expected '}'");
            nodes.push_back(statement(level));
        }
        return nodes;
    }
public:
    Parser(Tokens &input, bool keep) : tokens(input), preserve(keep) {}
    vector<Decl> program(vector<Token> *imports) {
        vector<Decl> result;
        while (eat("import")) {
            auto path = peek();
            if (path.kind != Kind::literal) fail(path.at, "E210", "expected a quoted .rj path");
            if (imports) imports->push_back(path);
            advance();
            need(";");
        }
        while (peek().kind != Kind::end) {
            if (eat("struct")) {
                Decl d{name()};
                d.record = true;
                d.result = {Type::record, d.name.text};
                need("{");
                do {
                    auto id = name();
                    need(":");
                    d.params.push_back({id, type()});
                } while (eat(",") && peek().text != "}");
                need("}");
                result.push_back(std::move(d));
                continue;
            }
            bool external = eat("extern");
            bool agent = !external && eat("agent");
            if (!agent && !eat("fn")) fail(peek().at, "E200", "expected 'struct', 'fn' or 'agent'");
            Decl d{name()};
            d.external = external;
            need("(");
            if (!eat(")")) {
                do {
                    auto id = name();
                    need(":");
                    Type t = !agent && eat("bytes") ? Type::bytes :
                             !agent && eat("buffer") ? Type::buffer : type();
                    d.params.push_back({id, t});
                } while (eat(","));
                need(")");
            }
            if (agent) {
                if (d.params.size() != 1)
                    fail(d.name.at, "E209", "an agent takes exactly one message parameter");
                need("capacity");
                d.capacity = number(size());
            } else if (eat("->")) d.result = type();
            if (external) {
                if (d.result == Type::str)
                    fail(d.name.at, "E331", "native functions cannot return strings, use an output bytes parameter");
                need(";");
                result.push_back(std::move(d));
                continue;
            }
            need("{");
            if (agent) {
                while (peek().text == "state") d.states.push_back(binding(take()));
            }
            d.body = block(0);
            result.push_back(std::move(d));
        }
        return result;
    }
};

vector<Decl> parse(Tokens &&tokens, vector<Token> &imports) {
    return Parser(tokens, false).program(&imports);
}

void check_syntax(Tokens &tokens) {
    Parser(tokens, true).program(nullptr);
}
}
