#include "layout/floats.h"

#include <algorithm>
#include <utility>

namespace de {

const FloatLayout& layoutOf(const Image& image) {
    static const FloatLayout none;
    return image.layout ? *image.layout : none;
}

bool takesRoom(const Image& image) {
    const WrapMode wrap = layoutOf(image).wrap;
    return wrap != WrapMode::InFront && wrap != WrapMode::Behind;
}

namespace {

// `length` of a float from `from` on, in the stretch that its alignment counts for.
Emu placeOf(const FloatPosition& position, Emu from, Emu room, Emu length) {
    switch (position.alignment.value_or(FloatAlignment::Start)) {
    case FloatAlignment::Center:
        return from + (room - length) / 2;
    case FloatAlignment::End:
    case FloatAlignment::Outside:
        return from + room - length;
    default:
        return from + (position.alignment ? 0 : limited(position.offset, -maxLength));
    }
}

} // namespace

Rect floatRect(const Image& image, const FloatFrame& frame) {
    const FloatLayout& layout = layoutOf(image);
    Rect result{0, 0, limited(image.width, 1), limited(image.height, 1)};
    const Rect& across = layout.horizontal.origin == FloatOrigin::Page     ? frame.page
                         : layout.horizontal.origin == FloatOrigin::Margin ? frame.margins
                                                                           : frame.column;
    result.x = placeOf(layout.horizontal, across.x, across.width, result.width);
    if (layout.vertical.origin == FloatOrigin::Page || layout.vertical.origin == FloatOrigin::Margin) {
        const Rect& down = layout.vertical.origin == FloatOrigin::Page ? frame.page : frame.margins;
        result.y = frame.isCell ? placeOf(layout.vertical, down.y, 0, 0)
                                : placeOf(layout.vertical, down.y, down.height, result.height);
    } else {
        result.y = placeOf(layout.vertical, frame.paragraph, 0, 0);
    }
    const auto stay = [](Emu at, Emu length, Emu from, Emu room) {
        return std::max(std::min(at, from + room - length), from);
    };
    if (frame.isCell && !takesRoom(image)) // the page is not known here, see keepOnPage()
        return result;
    result.x = stay(result.x, result.width, frame.page.x, frame.page.width);
    result.y = frame.isCell ? std::max(result.y, frame.paragraph)
                            : stay(result.y, result.height, frame.page.y, frame.page.height);
    return result;
}

Exclusion exclusionOf(const Image& image, const Rect& rect) {
    const FloatLayout& layout = layoutOf(image);
    const Emu left = limited(layout.distanceLeft), top = limited(layout.distanceTop);
    return {{rect.x - left, rect.y - top, left + rect.width + limited(layout.distanceRight),
             top + rect.height + limited(layout.distanceBottom)},
            layout.side,
            layout.wrap == WrapMode::TopAndBottom};
}

namespace {

bool touches(const Rect& rect, Emu y, Emu height, Emu left, Emu right) {
    return rect.y < y + height && y < rect.y + rect.height && rect.x < right && left < rect.x + rect.width;
}

} // namespace

std::vector<LineRoom::Slot> LineRoom::slotsAt(Emu y, Emu height, Emu left, Emu right) const {
    std::vector<Slot> result{{left, right, false}};
    for (const Exclusion& each : exclusions) {
        if (!touches(each.rect, y, height, left, right))
            continue;
        if (each.isAcross)
            return {};
        Emu from = each.rect.x, to = from + each.rect.width;
        const bool isLeftLarger = from - left >= right - to;
        if (each.side == WrapSide::Left || (each.side == WrapSide::Largest && isLeftLarger))
            to = right;
        else if (each.side == WrapSide::Right || each.side == WrapSide::Largest)
            from = left;
        std::vector<Slot> rest;
        for (const Slot& slot : result) {
            if (slot.right <= from || to <= slot.left) {
                rest.push_back(slot);
                continue;
            }
            if (slot.left < from)
                rest.push_back({slot.left, from, true});
            if (to < slot.right)
                rest.push_back({to, slot.right, true});
        }
        result = std::move(rest);
    }
    std::erase_if(result, [](const Slot& slot) { return slot.isCut && slot.right - slot.left < leastSlot; });
    return result;
}

std::optional<Emu> LineRoom::below(Emu y, Emu height, Emu left, Emu right) const {
    std::optional<Emu> result;
    for (const Exclusion& each : exclusions)
        if (const Emu end = each.rect.y + each.rect.height;
            touches(each.rect, y, height, left, right) && (!result || end < *result))
            result = end;
    return result;
}

} // namespace de
