#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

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

// Text as capitals show it (SPEC 4.4), which the document never holds.
struct UpperText {
    // Some of the text and what it becomes, as an OffsetMap takes it: the lengths are the same, or `length`
    // is 1. If any letter changes, all do, but for the marks on them; only such parts are small in small
    // capitals.
    struct Part {
        std::uint32_t length = 0, upperLength = 0;
        bool isChanged = false;

        friend bool operator==(const Part&, const Part&) = default;
    };
    std::u16string text;
    std::vector<Part> parts; // in order, none empty
};
// In upper case, without the rules of any language: an i has no dot in Turkish either. A letter that has no
// capital becomes several, such as U+00DF, which becomes SS.
UpperText upperCase(std::u16string_view text);

// Text for comparing without regard to case, by the full case folding of Unicode without the rules of any
// language: U+00DF is ss.
struct FoldedText {
    std::u16string text;
    // For each unit where the character that it stands for begins, and at the end the length of the original.
    std::vector<std::uint32_t> origins;
};
FoldedText foldCase(std::u16string_view text);

// What is at an offset. Every end of a word is one of a cluster.
enum class TextBreak : std::uint8_t { None, Grapheme, Word };
// For each offset, the end included, whether a cluster ends or starts there, and also a range as wordAt()
// gives it. Takes time in proportion to the text, whatever is in it.
std::vector<TextBreak> breaksOf(std::u16string_view text);

} // namespace de
