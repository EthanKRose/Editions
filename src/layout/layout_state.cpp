#include "layout/layout_state.h"

#include <algorithm>
#include <span>
#include <utility>

namespace de {

bool operator==(const PlacedLine& a, const PlacedLine& b) { return a.y == b.y && isEqual(a.line, b.line); }

bool operator==(const Fragment& a, const Fragment& b) {
    return a.block == b.block && isEqual(a.props, b.props) && a.lines == b.lines &&
           isEqual(a.content, b.content) && isEqual(a.labelLook, b.labelLook) && a.box == b.box;
}

bool NotesLeft::operator==(const NotesLeft& other) const {
    if (!all || !other.all)
        return all == other.all;
    const auto from = [](const NotesLeft& left) { return std::span(*left.all).subspan(left.next); };
    return at == other.at && width == other.width &&
           ((all == other.all && next == other.next) || std::ranges::equal(from(*this), from(other)));
}

bool operator==(const Checkpoint& a, const Checkpoint& b) {
    return a.block == b.block && a.offset == b.offset && a.linesBefore == b.linesBefore &&
           a.notesBefore == b.notesBefore && a.notesBeforeTable == b.notesBeforeTable &&
           (a.inside == b.inside || (a.inside && b.inside && *a.inside == *b.inside)) &&
           a.isInBox == b.isInBox && a.isAfterBreak == b.isAfterBreak && isEqual(a.section, b.section) &&
           a.notes == b.notes && a.floats == b.floats;
}

bool operator==(const PlacedFragment& a, const PlacedFragment& b) {
    return a.origin == b.origin && a.width == b.width && a.cell == b.cell && a.isRepeated == b.isRepeated &&
           a.region == b.region && a.inColumn == b.inColumn && isEqual(a.fragment, b.fragment);
}

bool operator==(const PlacedFloat& a, const PlacedFloat& b) {
    return isEqual(a.image, b.image) && a.rect == b.rect && a.from == b.from && a.id == b.id &&
           a.at == b.at && a.cell == b.cell && a.isRepeated == b.isRepeated && a.region == b.region &&
           a.inColumn == b.inColumn;
}

bool operator==(const Content& a, const Content& b) {
    return a.items == b.items && a.cells == b.cells && a.lines == b.lines && a.floats == b.floats;
}

void append(Content& to, const Content& added, Point at, std::uint32_t around) {
    const auto base = static_cast<std::uint32_t>(to.cells.size());
    const auto inside = [&](std::uint32_t cell) { return cell == noCell ? around : base + cell; };
    for (PlacedFragment each : added.items) {
        each.origin = {each.origin.x + at.x, each.origin.y + at.y};
        each.cell = inside(each.cell);
        to.items.push_back(std::move(each));
    }
    const auto moved = [&at](Rect rect) {
        return Rect{rect.x + at.x, rect.y + at.y, rect.width, rect.height};
    };
    for (CellBox each : added.cells) {
        each.rect = moved(each.rect);
        each.around = inside(each.around);
        to.cells.push_back(each);
    }
    for (TableLine each : added.lines) {
        each.rect = moved(each.rect);
        to.lines.push_back(each);
    }
    for (PlacedFloat each : added.floats) {
        each.rect = moved(each.rect);
        each.from = {each.from.x + at.x, each.from.y + at.y};
        each.cell = inside(each.cell);
        to.floats.push_back(std::move(each));
    }
}

bool operator==(const PageLayout& a, const PageLayout& b) {
    return a.start == b.start && a.end == b.end && a.width == b.width && a.height == b.height &&
           a.body == b.body && a.header == b.header && a.footer == b.footer && a.columns == b.columns &&
           a.notes == b.notes && static_cast<const Content&>(a) == static_cast<const Content&>(b);
}

bool LayoutState::Role::operator==(const Role& other) const {
    return section == other.section && last == other.last && number == other.number && part == other.part &&
           isBlank == other.isBlank;
}

bool operator==(const LayoutState& a, const LayoutState& b) {
    return a.roles == b.roles && std::ranges::equal(a.pages, b.pages, isEqual<PageLayout>);
}

} // namespace de
