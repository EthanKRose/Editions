#pragma once

#include "core/style/numbering.h"
#include "core/style/style_index.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <unordered_map>

namespace de {

// The last list level: there are nine, 0 to 8.
inline constexpr std::uint32_t maxListLevel = 8;

// How many numStyleLinks are followed from one definition to another. A longer chain, or a circle, leads
// nowhere.
inline constexpr int maxNumStyleLinks = 8;

// One level of one list, after numStyleLink and overrides. The pointers are into the Numbering.
struct ListLevel {
    const AbstractNumbering* definition = nullptr; // where the levels are; lists that share it share a count
    const NumberingLevel* level = nullptr;         // null: the list does not define this level
    std::optional<std::uint32_t> startOverride;
};

// The levels of the lists of one document, each list resolved when first asked for and then remembered. It
// points into the numbering and the style index, which must outlive it. One thread at a time.
class ListLevels {
public:
    ListLevels(const Numbering& numbering, const StyleIndex& styles);

    // Null for NumId 0 and for a list or definition that does not exist. A level above maxListLevel counts as
    // maxListLevel. The result lives as long as this object.
    const ListLevel* find(NumId list, std::uint32_t level);

private:
    using Levels = std::array<ListLevel, maxListLevel + 1>;
    using Defined = std::array<const NumberingLevel*, maxListLevel + 1>;

    const AbstractNumbering* follow(const AbstractNumbering& from) const; // one numStyleLink, or null
    const AbstractNumbering* withLevels(const AbstractNumbering& start) const;
    const Defined& definedBy(const AbstractNumbering& definition);

    const StyleIndex* styles_;
    std::unordered_map<NumId, const NumberingInstance*> instances_;
    std::unordered_map<AbstractNumId, const AbstractNumbering*> abstracts_;
    std::unordered_map<std::string_view, const AbstractNumbering*> styleLinks_;
    std::unordered_map<const AbstractNumbering*, Defined> defined_;
    std::unordered_map<NumId, Levels> lists_;
};

} // namespace de
