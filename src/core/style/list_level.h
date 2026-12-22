#pragma once

#include "core/style/numbering.h"
#include "core/style/stylesheet.h"

#include <cstdint>
#include <optional>

namespace de {

// The last list level: there are nine, 0 to 8.
inline constexpr std::uint32_t maxListLevel = 8;

// One level of one list, after numStyleLink and overrides. The pointers are into the Numbering passed to
// findListLevel.
struct ListLevel {
    const AbstractNumbering* definition = nullptr; // where the levels are; lists that share it share a count
    const NumberingLevel* level = nullptr;         // null: the list does not define this level
    std::optional<std::uint32_t> startOverride;
};

// Empty for NumId 0 and for a list or definition that does not exist. A level above maxListLevel counts as
// maxListLevel. A numStyleLink that leads nowhere or in a circle is followed only as far as it goes.
std::optional<ListLevel> findListLevel(const Numbering& numbering, const StyleSheet& styles, NumId list,
                                       std::uint32_t level);

} // namespace de
