#include "core/style/list_level.h"

#include <algorithm>
#include <string>

namespace de {

ListLevels::ListLevels(const Numbering& numbering, const StyleIndex& styles) : styles_(&styles) {
    // Of two with one ID the first counts.
    for (const NumberingInstance& instance : numbering.instances)
        instances_.try_emplace(instance.id, &instance);
    for (const AbstractNumbering& definition : numbering.abstracts) {
        abstracts_.try_emplace(definition.id, &definition);
        if (definition.styleLink && !definition.numStyleLink)
            styleLinks_.try_emplace(*definition.styleLink, &definition);
    }
}

// The definition behind the numbering style that `from` links to: through that style's list, or else by the
// styleLink of a definition.
const AbstractNumbering* ListLevels::follow(const AbstractNumbering& from) const {
    if (!from.numStyleLink)
        return nullptr;
    const Style* style = styles_->find(*from.numStyleLink, StyleKind::Numbering);
    if (style && style->paragraph && style->paragraph->numbering) {
        const auto list = instances_.find(*style->paragraph->numbering);
        if (list != instances_.end()) {
            const auto found = abstracts_.find(list->second->abstractId);
            if (found != abstracts_.end() && found->second != &from)
                return found->second;
        }
    }
    const auto linked = styleLinks_.find(*from.numStyleLink);
    return linked != styleLinks_.end() ? linked->second : nullptr;
}

const AbstractNumbering* ListLevels::withLevels(const AbstractNumbering& start) const {
    const AbstractNumbering* at = &start;
    for (int links = 0; const AbstractNumbering* next = follow(*at); ++links) {
        if (links == maxNumStyleLinks)
            return &start;
        at = next;
    }
    return at;
}

const ListLevels::Defined& ListLevels::definedBy(const AbstractNumbering& definition) {
    const auto [entry, added] = defined_.try_emplace(&definition);
    if (added)
        for (const NumberingLevel& level : definition.levels)
            if (level.level <= maxListLevel && !entry->second[level.level])
                entry->second[level.level] = &level;
    return entry->second;
}

const ListLevel* ListLevels::find(NumId list, std::uint32_t level) {
    level = std::min(level, maxListLevel);
    if (const auto known = lists_.find(list); known != lists_.end())
        return &known->second[level];

    if (list == NumId{})
        return nullptr;
    const auto instance = instances_.find(list);
    if (instance == instances_.end())
        return nullptr;
    const auto abstract = abstracts_.find(instance->second->abstractId);
    if (abstract == abstracts_.end())
        return nullptr;

    const AbstractNumbering* definition = withLevels(*abstract->second);
    const Defined& defined = definedBy(*definition);
    Levels levels;
    for (std::uint32_t i = 0; i <= maxListLevel; ++i)
        levels[i] = {definition, defined[i], {}};
    std::array<bool, maxListLevel + 1> overridden{};
    for (const LevelOverride& changed : instance->second->overrides) {
        if (changed.level > maxListLevel || overridden[changed.level])
            continue;
        overridden[changed.level] = true;
        levels[changed.level].startOverride = changed.start;
        if (changed.definition)
            levels[changed.level].level = &*changed.definition;
    }
    return &lists_.try_emplace(list, levels).first->second[level];
}

} // namespace de
