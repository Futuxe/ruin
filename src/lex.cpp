#include "ruin.hpp"
#include <cstdio>

namespace rj {
static bool alpha(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}
static bool digit(char c) { return c >= '0' && c <= '9'; }

// Encode user bytes independently of the C source character set and trigraphs.
string cstr(const string &value) {
    string out = "\"";
    for (unsigned char c : value) {
        if (c >= 32 && c <= 126 && c != '"' && c != '\\' && c != '?') out += c;
        else {
            char buf[5];
            std::snprintf(buf, sizeof buf, "\\%03o", c);
            out += buf;
        }
    }
    return out + '"';
}

string json(const string &value) {
    string out = "\"";
    for (unsigned char c : value) {
        if (c == '"' || c == '\\') out += '\\';
        if (c >= 32) out += c;
        else {
            char buf[7];
            std::snprintf(buf, sizeof buf, "\\u%04x", c);
            out += buf;
        }
    }
    return out + '"';
}

vector<Token> lex(const string &s) {
    vector<Token> out;
    size_t i = 0;
    Site pos;
    auto take = [&]() {
        char c = s[i++];
        if (c == '\n') { ++pos.line; pos.column = 1; }
        else ++pos.column;
        return c;
    };
    while (i < s.size()) {
        auto at = pos;
        size_t first = i;
        char c = take();
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        Kind kind;
        if (alpha(c)) {
            while (alpha(s[i]) || digit(s[i])) take();
            kind = Kind::word;
        } else if (digit(c)) {
            while (digit(s[i])) take();
            kind = Kind::number;
        } else if (c == '/' && s[i] == '/') {
            while (i < s.size() && s[i] != '\n' && s[i] != '\r') take();
            kind = Kind::comment;
        } else if (c == '"') {
            while (i < s.size() && s[i] != '"') {
                if (s[i] == '\r' || s[i] == '\n' || !s[i])
                    fail(at, "E101", "expected closing quote before end of line");
                if (take() == '\\') {
                    if (i == s.size() || string("nrt\"\\").find(s[i]) == string::npos)
                        fail(pos, "E102", "invalid escape, use n, r, t, quote or backslash");
                    take();
                }
            }
            if (i == s.size()) fail(at, "E101", "unterminated string");
            take();
            kind = Kind::literal;
        } else {
            if (string("(){}[],;:+-*/%!=<>").find(c) == string::npos &&
                !((c == '&' || c == '|') && s[i] == c))
                fail(at, "E100", "unexpected byte in source");
            if ((s[i] == '=' && string("!=<>").find(c) != string::npos) ||
                (c == '-' && s[i] == '>') || ((c == '&' || c == '|') && s[i] == c)) take();
            kind = Kind::symbol;
        }
        out.push_back({kind, s.substr(first, i - first), at});
    }
    out.push_back({Kind::end, "", pos});
    return out;
}
}

namespace rj {
string unquote(const Token &t) {
    string s;
    for (size_t i = 1; i + 1 < t.text.size(); ++i) {
        char c = t.text[i];
        if (c == '\\') {
            c = t.text[++i];
            if (c == 'n') c = '\n';
            if (c == 'r') c = '\r';
            if (c == 't') c = '\t';
        }
        s += c;
    }
    return s;
}
}
