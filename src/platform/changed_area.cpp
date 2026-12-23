#include "platform/changed_area.h"

#include "platform/page_painter.h"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <ranges>

namespace de {

Emu reachOf(const Line& line) {
    Emu result = 0;
    for (const LinePart& part : line.parts) {
        Emu moved = 0;
        for (const GlyphSpan& span : part.glyphs.visual)
            for (const Point& position : span.positions)
                moved = std::max(moved, std::abs(position.y));
        result = std::max({result, part.height, part.glyphs.ascent + part.glyphs.descent + moved});
    }
    return result;
}

std::optional<Rect> changedArea(const PageLayout& before, const PageLayout& after) {
    const auto [oldFrom, newFrom] = std::ranges::mismatch(before.items, after.items);
    const auto [oldTo, newTo] =
        std::ranges::mismatch(std::ranges::subrange(oldFrom, before.items.end()) | std::views::reverse,
                              std::ranges::subrange(newFrom, after.items.end()) | std::views::reverse);
    Emu top = std::numeric_limits<Emu>::max(), bottom = std::numeric_limits<Emu>::min();
    const auto add = [&](const PlacedFragment& placed) {
        for (const PlacedLine& line : placed.fragment->lines) {
            const Emu reach = reachOf(*line.line), start = placed.origin.y + line.y;
            top = std::min(top, start - reach);
            bottom = std::max(bottom, start + line.line->height + reach);
        }
        if (const std::optional<ParagraphBox>& box = placed.fragment->box) {
            top = std::min(top, placed.origin.y + box->rect.y);
            bottom = std::max(bottom, placed.origin.y + box->rect.y + box->rect.height);
        }
    };
    std::for_each(oldFrom, oldTo.base(), add);
    std::for_each(newFrom, newTo.base(), add);
    if (top > bottom)
        return {};
    return Rect{0, top, after.width, bottom - top};
}

} // namespace de
