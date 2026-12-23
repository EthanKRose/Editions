#pragma once

#include "core/style/stylesheet.h"

#include <array>
#include <string_view>
#include <unordered_map>

namespace de {

// The styles of one sheet by ID, built once so that a lookup does not search the sheet. It points into the
// sheet, which must outlive it.
class StyleIndex {
public:
    explicit StyleIndex(const StyleSheet& sheet);

    // The first style with this ID, if it is of this kind; otherwise null.
    const Style* find(std::string_view id, StyleKind kind) const;
    // The default style of the kind, or null.
    const Style* fallback(StyleKind kind) const;

private:
    std::unordered_map<std::string_view, const Style*> byId_;
    std::array<const Style*, 4> defaults_{}; // one per kind
};

} // namespace de
