#pragma once

#include "core/model/document.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace de {

// The label of one list paragraph. Derived data, never stored in the model (SPEC 4.4).
struct ListLabel {
    BlockId paragraph;
    NumId list;
    std::uint32_t level = 0;
    std::u16string text; // at most maxLabelLength units, from no more of the level text than that
    LabelSuffix suffix = LabelSuffix::Tab;
    Alignment alignment = Alignment::Start;
};

inline constexpr std::size_t maxLabelLength = 256;

// A label for every list paragraph of every story, the body first, each story in document order. Each story
// counts on its own: only the body is one flow of pages. A level that the list does not define gives an empty
// label. Tracked deletions are counted like anything else.
std::vector<ListLabel> computeListLabels(const Document& document);

} // namespace de
