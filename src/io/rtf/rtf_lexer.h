#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace de {

// Internal to src/io/rtf.

// The parts that an RTF file is made of. Points into the file.
struct RtfToken {
    enum class Kind : std::uint8_t {
        Open,   // {
        Close,  // }
        Word,   // \name, \name-12
        Symbol, // a backslash and one other character, which is `byte`
        Hex,    // \'8e, which is `byte`
        Text,   // without ends of lines
        End
    };
    Kind kind = Kind::End;
    unsigned char byte = 0;
    std::string_view text;     // the name, or the text
    std::optional<int> number; // of a word; one that is too large counts as the largest
};

// Splits a file. Nothing fails, whatever the bytes are.
class RtfLexer {
public:
    explicit RtfLexer(std::string_view file) : file_(file) {}

    RtfToken next();
    // The next bytes as they are, after \bin. Fewer if the file ends before.
    std::string_view take(std::size_t count);

private:
    RtfToken afterBackslash();

    std::string_view file_;
    std::size_t at_ = 0;
};

} // namespace de
