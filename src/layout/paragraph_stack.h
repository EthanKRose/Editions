#pragma once

#include "layout/flow_cache.h"
#include "layout/fragment.h"

#include <cstddef>
#include <optional>
#include <vector>

namespace de {

// Lines of one paragraph, or the box of an opaque block, below others in a region.
struct StackedLines {
    const Flow* flow = nullptr; // null: rows of a table are there instead
    std::size_t first = 0, count = 0;
    Emu y = 0;             // of the first line, in the region
    bool isJoined = false; // shares its box with what comes next, here or on the next page
};

// The boxes of the lines in a region of this width, which reaches down to the box that shares it. `isInBox`:
// the first paragraph goes on with a box of an earlier page; `isCut`: the last one goes on on the next page.
std::vector<std::optional<ParagraphBox>> boxesOf(const std::vector<StackedLines>& stack, Emu width,
                                                 bool isInBox, bool isCut);

// What is between the last line of a paragraph and the first one of the next, with borders. `isJoined`: they
// share a box.
Emu gapBetween(const ParagraphProps& above, const ParagraphProps& below, bool isJoined);

Ref<Fragment> fragmentOf(BlockId block, const StackedLines& lines, const std::optional<ParagraphBox>& box);

} // namespace de
