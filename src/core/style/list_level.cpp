#include "core/style/list_level.h"

#include <algorithm>
#include <string>
#include <unordered_set>

namespace de {

namespace {

// The definition that holds the levels of `start`: itself, or the one behind the numbering style it links to,
// through that style's list or else by the styleLink of a definition.
const AbstractNumbering* withLevels(const Numbering& numbering, const StyleSheet& styles,
                                    const AbstractNumbering* start) {
    const AbstractNumbering* at = start;
    std::unordered_set<const AbstractNumbering*> seen;
    while (at->numStyleLink && seen.insert(at).second) {
        const std::string& name = *at->numStyleLink;
        const AbstractNumbering* next = nullptr;
        const Ref<Style> style = styles.find(name);
        if (style && style->kind == StyleKind::Numbering && style->paragraph && style->paragraph->numbering)
            if (const NumberingInstance* list = numbering.findInstance(*style->paragraph->numbering))
                next = numbering.findAbstract(list->abstractId);
        if (!next || next == at) {
            const auto linked = std::ranges::find_if(numbering.abstracts, [&](const AbstractNumbering& each) {
                return each.styleLink == name && !each.numStyleLink;
            });
            if (linked != numbering.abstracts.end())
                next = &*linked;
        }
        if (!next)
            break;
        at = next;
    }
    return at;
}

} // namespace

std::optional<ListLevel> findListLevel(const Numbering& numbering, const StyleSheet& styles, NumId list,
                                       std::uint32_t level) {
    if (list == NumId{})
        return std::nullopt;
    const NumberingInstance* instance = numbering.findInstance(list);
    if (!instance)
        return std::nullopt;
    const AbstractNumbering* abstract = numbering.findAbstract(instance->abstractId);
    if (!abstract)
        return std::nullopt;

    ListLevel result;
    result.definition = withLevels(numbering, styles, abstract);
    level = std::min(level, maxListLevel);
    const auto found = std::ranges::find(result.definition->levels, level, &NumberingLevel::level);
    if (found != result.definition->levels.end())
        result.level = &*found;
    const auto changed = std::ranges::find(instance->overrides, level, &LevelOverride::level);
    if (changed != instance->overrides.end()) {
        result.startOverride = changed->start;
        if (changed->definition)
            result.level = &*changed->definition;
    }
    return result;
}

} // namespace de
