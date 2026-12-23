#pragma once

#include "property/generator.h"

#include <cstddef>
#include <vector>

// What the files with commands for the generator share.
namespace de::test::property {

void moveCaret(Session& session, const Choices& choices);
// Both ends anywhere near each other, so often in different containers, and backwards as often as forwards.
void selectNearby(Session& session, const Choices& choices);
// As a user would, who selects first.
void selectIfNothingIs(Session& session, const Choices& choices);
// A caret or a selection in a table, half of the time in a merged cell.
void selectInTable(Session& session, const Choices& choices);

constexpr std::size_t largestDocument = 400; // as sizeOf() counts it
std::size_t sizeOf(const Document& document);

// Those for the look of tables, sections, styles and pictures, and for headers and footers, in
// layout_commands.cpp.
std::vector<EditCommand> layoutCommands();
// Those of find and replace, in find_commands.cpp.
std::vector<EditCommand> findCommands();

} // namespace de::test::property
