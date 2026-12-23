#pragma once

#include <cstddef>
#include <string_view>

namespace de {

// Offsets are UTF-16 code units. Every function accepts any offset, also inside a cluster or a surrogate
// pair; an offset past the end counts as the end. None of them keeps the text.

// A range of text, from begin up to but not including end.
struct WordRange {
    std::size_t begin, end;
};

// The first grapheme cluster boundary after offset; the length if there is none.
std::size_t nextGrapheme(std::u16string_view text, std::size_t offset);

// The last grapheme cluster boundary before offset; 0 if there is none.
std::size_t prevGrapheme(std::u16string_view text, std::size_t offset);

// The run of one character category (word, space or punctuation) around offset, at the end of the text the
// last one. A newline and an object character are each a range of their own. Not dictionary based.
WordRange wordAt(std::u16string_view text, std::size_t offset);

// Where the word before offset starts, and where the one after it ends: how far one deletion of a word goes.
// The spaces between it and offset belong to it; an object or a newline ends them and is a word of its own.
std::size_t prevWord(std::u16string_view text, std::size_t offset);
std::size_t nextWord(std::u16string_view text, std::size_t offset);

} // namespace de
