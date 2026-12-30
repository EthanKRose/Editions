#include "platform/changed_area.h"

#include "platform/page_painter.h"

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <ranges>
#include <vector>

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

namespace {

// Calls `add` with all from the first to the last one that is not in both, of each list.
template <class Item, class Add>
void addChanged(const std::vector<Item>& before, const std::vector<Item>& after, const Add& add) {
    const auto [oldFrom, newFrom] = std::ranges::mismatch(before, after);
    const auto [oldTo, newTo] =
        std::ranges::mismatch(std::ranges::subrange(oldFrom, before.end()) | std::views::reverse,
                              std::ranges::subrange(newFrom, after.end()) | std::views::reverse);
    std::for_each(oldFrom, oldTo.base(), add);
    std::for_each(newFrom, newTo.base(), add);
}

} // namespace

std::optional<Rect> changedArea(const PageLayout& before, const PageLayout& after) {
    Emu top = std::numeric_limits<Emu>::max(), bottom = std::numeric_limits<Emu>::min();
    const auto add = [&](Emu y, Emu height) {
        top = std::min(top, y);
        bottom = std::max(bottom, y + height);
    };
    addChanged(before.items, after.items, [&](const PlacedFragment& placed) {
        for (const PlacedLine& line : placed.fragment->lines) {
            const Emu reach = reachOf(*line.line);
            add(placed.origin.y + line.y - reach, line.line->height + 2 * reach);
        }
        if (const std::optional<ParagraphBox>& box = placed.fragment->box)
            add(placed.origin.y + box->rect.y, box->rect.height);
    });
    addChanged(before.cells, after.cells, [&](const CellBox& cell) { add(cell.rect.y, cell.rect.height); });
    constexpr Emu over = 8 * emuPerPoint; // what is a pixel at least, however small the page is shown
    addChanged(before.lines, after.lines,
               [&](const TableLine& line) { add(line.rect.y - over, line.rect.height + 2 * over); });
    addChanged(before.floats, after.floats,
               [&](const PlacedFloat& each) { add(each.rect.y - over, each.rect.height + 2 * over); });
    // How much shows of a header that is cut off says nothing about its lines.
    for (const auto region : {&PageLayout::header, &PageLayout::footer})
        if (before.*region != after.*region)
            for (const Rect& rect : {(before.*region).rect, (after.*region).rect})
                add(rect.y, rect.height);
    if (top > bottom)
        return {};
    return Rect{0, top, after.width, bottom - top};
}

} // namespace de
