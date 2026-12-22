#include "core/style/style_index.h"

#include <cstddef>

namespace de {

StyleIndex::StyleIndex(const StyleSheet& sheet) {
    byId_.reserve(sheet.styles.size());
    for (const Ref<Style>& style : sheet.styles) {
        if (!style)
            continue;
        byId_.try_emplace(style->id, style.get());
        const auto kind = static_cast<std::size_t>(style->kind);
        if (style->isDefault && kind < defaults_.size() && !defaults_[kind])
            defaults_[kind] = style.get();
    }
}

const Style* StyleIndex::find(std::string_view id, StyleKind kind) const {
    const auto found = byId_.find(id);
    return found != byId_.end() && found->second->kind == kind ? found->second : nullptr;
}

const Style* StyleIndex::fallback(StyleKind kind) const {
    const auto index = static_cast<std::size_t>(kind);
    return index < defaults_.size() ? defaults_[index] : nullptr;
}

} // namespace de
