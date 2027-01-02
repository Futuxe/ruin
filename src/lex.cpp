#include "ruin.hpp"
#include <cstdio>
#include <string_view>

namespace rj {
static bool alpha(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}
static bool digit(char c) { return c >= '0' && c <= '9'; }

// Encode user bytes independently of the C source character set and trigraphs.
string cstr(const string &value) {
    string out;
    out.reserve(value.size() + 2);
    out += '"';
    for (unsigned char c : value) {
        if (c >= 32 && c <= 126 && c != '"' && c != '\\' && c != '?') out += c;
        else {
            // Exactly three octal digits keep a following digit separate.
            out += '\\';
            out += char('0' + (c >> 6));
            out += char('0' + ((c >> 3) & 7));
            out += char('0' + (c & 7));
        }
    }
    out += '"';
    return out;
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

// Strict UTF-8 (exclude surrogates, overlong encodings and embedded NUL).
static void validate(const string &s, size_t file) {
    Site at{1, 1, file};
    for (size_t i = 0; i < s.size();) {
        unsigned char c = s[i];
        if (!c || (c == '\r' && s[i + 1] != '\n'))
            fail(at, "E103", "use NUL-free UTF-8 and LF or CRLF line breaks");
        size_t n = c < 128 ? 1 : c < 194 ? 0 : c < 224 ? 2 : c < 240 ? 3 : c <= 244 ? 4 : 0;
        unsigned char next = s[i + 1];
        if (!n || i + n > s.size() || (c == 224 && next < 160) || (c == 237 && next > 159) ||
            (c == 240 && next < 144) || (c == 244 && next > 143))
            fail(at, "E103", "invalid UTF-8 sequence");
        for (size_t j = 1; j < n; ++j)
            if ((s[i + j] & 192) != 128) fail(at, "E103", "invalid UTF-8 sequence");
        i += n;
        at.column += int(n);
        if (c == '\n') { ++at.line; at.column = 1; }
    }
}

Tokens lex(const string &s, size_t file) {
    constexpr std::string_view escapes = "nrt\"\\";
    constexpr std::string_view symbols = "(){}[],;:.+-*/%!=<>";
    constexpr std::string_view comparisons = "!=<>";
    validate(s, file);
    Tokens out;
    size_t i = 0;
    Site pos{1, 1, file};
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
            if (s.compare(i, 3, "i64") == 0) {
                take(); take(); take();
                kind = Kind::signed_number;
            }
        } else if (c == '.' && s[i] == '.') {
            take();
            kind = Kind::symbol;
        } else if (c == '/' && s[i] == '/') {
            while (i < s.size() && s[i] != '\n' && s[i] != '\r') take();
            kind = Kind::comment;
        } else if (c == '"') {
            while (i < s.size() && s[i] != '"') {
                if (s[i] == '\r' || s[i] == '\n' || !s[i])
                    fail(at, "E101", "expected closing quote before end of line");
                if (take() == '\\') {
                    if (i == s.size() || escapes.find(s[i]) == std::string_view::npos)
                        fail(pos, "E102", "invalid escape, use n, r, t, quote or backslash");
                    take();
                }
            }
            if (i == s.size()) fail(at, "E101", "unterminated string");
            take();
            kind = Kind::literal;
        } else {
            if (symbols.find(c) == std::string_view::npos &&
                !((c == '&' || c == '|') && s[i] == c))
                fail(at, "E100", "unexpected byte in source");
            if ((s[i] == '=' && comparisons.find(c) != std::string_view::npos) ||
                (c == '-' && s[i] == '>') || ((c == '&' || c == '|') && s[i] == c)) take();
            kind = Kind::symbol;
        }
        if (out.size() == 250000) fail(at, "E104", "source exceeds 250000 tokens");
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
