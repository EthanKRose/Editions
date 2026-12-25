#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace de {

// For src/core and the importers: reading the instruction of a field (SPEC 4.6), such as ` TOC \o "1-3" \h `.
// It may come from a hostile file: each function takes time in proportion to the text, and none fails.

struct FieldSwitch {
    char16_t letter = 0; // in lower case
    std::optional<std::u16string> value = {};
};

struct FieldInstruction {
    std::vector<std::u16string> words; // the field's name and its arguments, without quotes
    std::vector<FieldSwitch> switches;

    const FieldSwitch* find(char16_t letter) const; // the first one, or null
};

// `withValue`: the switches after which a word is their value and no argument of the field. In quotes, \" and
// \\ stand for one character.
FieldInstruction parseInstruction(std::u16string_view text, std::u16string_view withValue);

// The instruction with other words in the place of some, in quotes if they were. `renamed` gets each word
// without quotes, and returns nothing if it stays.
using RenameWord = std::function<std::optional<std::u16string>(std::u16string_view word)>;
std::u16string withWords(std::u16string_view text, const RenameWord& renamed);

// The number, if the text is digits only. One that is too large counts as the largest.
std::optional<std::uint32_t> parseNumber(std::u16string_view text);

// Levels as contents lists write them, from 1 to 9.
struct LevelRange {
    std::uint32_t first = 1, last = 9;

    bool contains(std::uint32_t level) const { return first <= level && level <= last; }
};
// Reads "2-4" or "3". Anything else means all levels.
LevelRange parseLevels(std::u16string_view text);

// Names in fields and of styles do not depend on the case of A to Z.
char16_t lowerCase(char16_t c);
std::u16string foldedName(std::u16string_view name); // in lower case, to look names up
bool equalIgnoringCase(std::u16string_view a, std::u16string_view b);

} // namespace de
