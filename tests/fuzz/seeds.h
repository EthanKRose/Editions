#pragma once

#include <array>
#include <string>
#include <string_view>
#include <vector>

// Good input, made here or from the fixtures, for each entry of fuzz_entries.h: what the normal tests change
// and libFuzzer starts from.
namespace fuzz {

std::vector<std::string> zipSeeds();
std::vector<std::string> descriptionSeeds();
std::vector<std::string> xmlSeeds();
std::vector<std::string> docxSeeds();
std::vector<std::string> textSeeds();
std::vector<std::string> markdownSeeds();
std::vector<std::string> rtfSeeds();

// The parts that an input of fuzz::docx() has, in this order.
inline constexpr std::array<std::string_view, 14> docxParts{
    "word/document.xml",    "word/notes.xml",
    "word/comments.xml",    "word/commentsExtended.xml",
    "word/styles.xml",      "word/numbering.xml",
    "word/h1.xml",          "word/f1.xml",
    "word/settings.xml",    "word/theme.xml",
    "word/endnotes.xml",    "word/people.xml",
    "word/commentsIds.xml", "word/commentsExtensible.xml"};

} // namespace fuzz
