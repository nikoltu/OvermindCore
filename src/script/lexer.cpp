#include "omc/script/lexer.hpp"

#include <cctype>

namespace omc::script {

namespace {

bool ident_start(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }
bool ident_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }
bool digit(char c) { return c >= '0' && c <= '9'; }

const char* const kPunct3[] = {"<<=", ">>="};
const char* const kPunct2[] = {"==", "!=", "<=", ">=", "&&", "||", "<<", ">>", "+=", "-=", "*=",
                               "/=", "%=", "&=", "|=", "^=", "->", "++", "--"};
const char kPunct1[] = "+-*/%<>=!&|^~(){}[];,.:?";

bool read_quoted(std::string_view src, std::size_t& i, char quote, int& line, std::string& out) {
    ++i;
    while (i < src.size()) {
        char c = src[i];
        if (c == quote) {
            ++i;
            return true;
        }
        if (c == '\n') ++line;
        if (c == '\\' && i + 1 < src.size()) {
            char e = src[i + 1];
            i += 2;
            switch (e) {
                case 'n': out.push_back('\n'); break;
                case 't': out.push_back('\t'); break;
                case 'r': out.push_back('\r'); break;
                case '0': out.push_back('\0'); break;
                case '\\': out.push_back('\\'); break;
                case '"': out.push_back('"'); break;
                case '\'': out.push_back('\''); break;
                default: out.push_back('\\'); out.push_back(e); break;
            }
            continue;
        }
        out.push_back(c);
        ++i;
    }
    return false;
}

}

LexResult lex(std::string_view src) {
    LexResult r;
    std::size_t i = 0;
    int line = 1;
    if (src.size() >= 3 && static_cast<unsigned char>(src[0]) == 0xEF &&
        static_cast<unsigned char>(src[1]) == 0xBB && static_cast<unsigned char>(src[2]) == 0xBF)
        i = 3;
    auto fail = [&](const std::string& msg) {
        r.error = msg;
        r.error_line = line;
    };
    while (i < src.size()) {
        char c = src[i];
        if (c == '\n') {
            ++line;
            ++i;
            continue;
        }
        if (std::isspace(static_cast<unsigned char>(c))) {
            ++i;
            continue;
        }
        if (c == '/' && i + 1 < src.size() && src[i + 1] == '/') {
            while (i < src.size() && src[i] != '\n') ++i;
            continue;
        }
        if (c == '/' && i + 1 < src.size() && src[i + 1] == '*') {
            i += 2;
            while (i + 1 < src.size() && !(src[i] == '*' && src[i + 1] == '/')) {
                if (src[i] == '\n') ++line;
                ++i;
            }
            if (i + 1 >= src.size()) {
                fail("unterminated block comment");
                return r;
            }
            i += 2;
            continue;
        }
        Token t;
        t.line = line;
        if (ident_start(c)) {
            std::size_t s = i;
            while (i < src.size() && ident_char(src[i])) ++i;
            t.kind = TokKind::Ident;
            t.text.assign(src.substr(s, i - s));
            r.tokens.push_back(std::move(t));
            continue;
        }
        if (digit(c) || (c == '.' && i + 1 < src.size() && digit(src[i + 1]))) {
            std::size_t s = i;
            if (c == '0' && i + 1 < src.size() && (src[i + 1] == 'x' || src[i + 1] == 'X')) {
                i += 2;
                while (i < src.size() && std::isxdigit(static_cast<unsigned char>(src[i]))) ++i;
                t.kind = TokKind::Int;
            } else {
                bool fixed = false;
                while (i < src.size() && digit(src[i])) ++i;
                if (i < src.size() && src[i] == '.') {
                    fixed = true;
                    ++i;
                    while (i < src.size() && digit(src[i])) ++i;
                }
                t.kind = fixed ? TokKind::Fixed : TokKind::Int;
            }
            if (i < src.size() && ident_char(src[i])) {
                fail("bad number literal");
                return r;
            }
            t.text.assign(src.substr(s, i - s));
            r.tokens.push_back(std::move(t));
            continue;
        }
        if (c == '"' || c == '\'') {
            t.kind = c == '"' ? TokKind::String : TokKind::Char;
            if (!read_quoted(src, i, c, line, t.text)) {
                fail("unterminated string literal");
                return r;
            }
            r.tokens.push_back(std::move(t));
            continue;
        }
        bool matched = false;
        for (const char* p : kPunct3)
            if (src.substr(i, 3) == p) {
                t.text = p;
                i += 3;
                matched = true;
                break;
            }
        if (!matched)
            for (const char* p : kPunct2)
                if (src.substr(i, 2) == p) {
                    t.text = p;
                    i += 2;
                    matched = true;
                    break;
                }
        if (!matched)
            for (const char* p = kPunct1; *p; ++p)
                if (*p == c) {
                    t.text.assign(1, c);
                    ++i;
                    matched = true;
                    break;
                }
        if (!matched) {
            fail(std::string("unexpected character '") + c + "'");
            return r;
        }
        t.kind = TokKind::Punct;
        r.tokens.push_back(std::move(t));
    }
    Token end;
    end.line = line;
    r.tokens.push_back(end);
    return r;
}

}
