#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace omc::script {

enum class TokKind : std::uint8_t { End, Ident, Int, Fixed, String, Char, Punct };

struct Token {
    TokKind kind = TokKind::End;
    std::string text;
    int line = 0;
};

struct LexResult {
    std::vector<Token> tokens;
    std::string error;
    int error_line = 0;
    bool ok() const { return error.empty(); }
};

LexResult lex(std::string_view src);

}
