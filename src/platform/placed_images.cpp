#include "platform/placed_images.h"

#include "layout/placed_floats.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <variant>

namespace de {

namespace {

// Up and down only for a region that is cut off, which is so at its lower end.
Rect common(const Rect& a, const Rect& b) {
    const Emu left = std::max(a.x, b.x), top = std::max(a.y, b.y);
    return {left, top, std::max<Emu>(std::min(a.x + a.width, b.x + b.width) - left, 0),
            std::max<Emu>(std::min(a.y + a.height, b.y + b.height) - top, 0)};
}

// The part of a rectangle that shows, as PagePainter draws it.
template <class Placed> Rect shownPart(const PageLayout& page, const Placed& placed, const Rect& rect) {
    Rect result = rect;
    if (placed.cell != noCell && page.cells[placed.cell].isClipped)
        result = common(result, page.cells[placed.cell].rect);
    const Region& region = placed.region == RegionKind::Header   ? page.header
                           : placed.region == RegionKind::Footer ? page.footer
                                                                 : page.body;
    if (region.isCut)
        result = common(result, {0, 0, page.width, region.rect.y + region.rect.height});
    return result;
}

} // namespace

bool hasLetterAt(const PageLayout& page, Point at) {
    for (const PlacedFragment& placed : page.items) {
        const Fragment& fragment = *placed.fragment;
        for (const PlacedLine& line : fragment.lines) {
            const Emu top = placed.origin.y + line.y, x = at.x - placed.origin.x;
            if (!fragment.content || at.y < top || at.y >= top + line.line->height)
                continue;
            for (const LinePart& part : line.line->parts) {
                const std::vector<PlacedCluster>& clusters = part.glyphs.clusters;
                const auto next = std::ranges::upper_bound(clusters, x - part.x, {}, &PlacedCluster::x);
                if (part.kind == LinePart::Kind::Text && x >= part.x && x < part.x + part.width &&
                    next != clusters.begin() && fragment.content->text[std::prev(next)->begin] != u' ')
                    return true;
            }
        }
    }
    return false;
}

std::vector<PlacedImage> placedImages(const PageLayout& page) {
    std::vector<PlacedImage> result;
    const FloatStack stack = stackOf(page);
    const auto addFloats = [&](std::size_t first, std::size_t last) {
        for (std::size_t i = first; i < last; ++i) {
            const PlacedFloat& each = *stack.all[i];
            result.push_back({each.image, each.rect, shownPart(page, each, each.rect), each.at, each.region,
                              each.isRepeated, each.from});
        }
    };
    addFloats(0, stack.firstInFront);
    for (const PlacedFragment& placed : page.items) {
        const Fragment& fragment = *placed.fragment;
        if (!fragment.content || fragment.content->items.empty())
            continue;
        const InlineContent& content = *fragment.content;
        for (const PlacedLine& line : fragment.lines)
            for (const LinePart& part : line.line->parts) {
                if (part.kind != LinePart::Kind::Object)
                    continue;
                const auto item =
                    std::ranges::lower_bound(content.items, part.begin, {}, &InlineItem::offset);
                if (item->kind != InlineItem::Kind::Image)
                    continue;
                PlacedImage found;
                found.image = std::get<Ref<Image>>(item->object);
                found.rect = {placed.origin.x + part.x,
                              placed.origin.y + line.y + line.line->baseline - part.height, part.width,
                              part.height};
                found.shown = shownPart(page, placed, found.rect);
                const bool isInField = std::ranges::any_of(content.fields, [&](const InlineField& field) {
                    return field.begin <= part.begin && part.begin < field.end;
                });
                if (!isInField)
                    found.at = Position{fragment.block, content.map.toModel(part.begin, Side::After)};
                found.region = placed.region;
                found.isRepeated = placed.isRepeated;
                found.from = placed.origin;
                result.push_back(std::move(found));
            }
    }
    addFloats(stack.firstInFront, stack.all.size());
    return result;
}

} // namespace de
