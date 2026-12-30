#include "layout/line_view.h"

#include <algorithm>
#include <iterator>
#include <limits>
#include <utility>

namespace de {

namespace {

// Whether a line has to end behind this character (class BK, CR, LF and NL of the line breaking algorithm).
bool isBreak(char16_t c) {
    return (c >= u'\n' && c <= u'\r') || c == u'\u0085' || c == u'\u2028' || c == u'\u2029';
}

CaretStop leftOf(const CaretUnit& unit) {
    return unit.isRight ? CaretStop{unit.end, Affinity::Before, unit.left}
                        : CaretStop{unit.begin, Affinity::After, unit.left};
}
CaretStop rightOf(const CaretUnit& unit) {
    return unit.isRight ? CaretStop{unit.begin, Affinity::After, unit.right}
                        : CaretStop{unit.end, Affinity::Before, unit.right};
}

} // namespace

Geometry::LineView::LineView(const LayoutState& state, const LineAt& at)
    : placed_(state.pages[at.page]->items[at.item]), fragment_(*placed_.fragment),
      line_(*fragment_.lines[at.line].line), content_(*fragment_.content), page_(at.page),
      top_(placed_.origin.y + fragment_.lines[at.line].y),
      isRight_(fragment_.props->rightToLeft.value_or(false)) {
    edge_ = placed_.origin.x + shownEnd(line_, content_, placed_.width, isRight_);
    addUnits();
    joinUnits();
    chooseSides();
}

bool Geometry::LineView::isWrapped(const Line& line, const InlineContent& content) {
    return line.end < content.text.size() && !line.endsPage &&
           !(line.end > line.begin && isBreak(content.text[line.end - 1]));
}

bool Geometry::LineView::isLast(const Line& line, const InlineContent& content) {
    return line.end == content.text.size() &&
           (line.endsPage || line.end == line.begin || !isBreak(content.text[line.end - 1]));
}

CaretStop Geometry::LineView::stop(std::size_t index) const {
    if (units_.empty())
        return {line_.begin, Affinity::After, placed_.origin.x + line_.start};
    return isOfLeft_[index] ? rightOf(units_[index - 1]) : leftOf(units_[index]);
}

Geometry::LineView::Found Geometry::LineView::find(const Caret& caret) const {
    if (units_.empty())
        return {0, stop(0).x, nullptr};
    const std::uint32_t offset = content_.map.toDisplay(caret.position.offset);
    const auto beside = [offset](Affinity side) {
        return [offset, side](const CaretUnit& unit) {
            return (side == Affinity::Before ? unit.end : unit.begin) == offset;
        };
    };
    Affinity side = caret.affinity;
    auto unit = std::ranges::find_if(units_, beside(side));
    if (unit == units_.end()) {
        side = side == Affinity::Before ? Affinity::After : Affinity::Before;
        unit = std::ranges::find_if(units_, beside(side));
    }
    if (unit == units_.end()) { // in a unit, behind its field: at the end of it
        side = Affinity::Before;
        unit = std::ranges::find_if(units_, [offset](const CaretUnit& each) { return each.end > offset; });
        unit = unit == units_.end() ? std::prev(unit) : unit;
    }
    const bool isAtRight = (side == Affinity::Before) != unit->isRight;
    const auto index = static_cast<std::size_t>(unit - units_.begin());
    Found result{index + (isAtRight ? 1U : 0U), isAtRight ? unit->right : unit->left, unit->text};
    if (!result.text) // beside a tab or an object, the text on the other side gives the height
        for (const CaretUnit& each : units_)
            if (each.text && (each.begin == offset || each.end == offset))
                result.text = each.text;
    return result;
}

Caret Geometry::LineView::hit(Emu x) const {
    if (units_.empty())
        return caretAt(stop(0));
    auto area = std::ranges::find_if(areas_, [x](const Area& each) { return x < each.right; });
    if (area == areas_.end())
        --area;
    if (!area->isUnit && x == area->left && area != areas_.begin() && std::prev(area)->isUnit)
        --area; // between the two, and the caret there is one of this unit
    if (area != areas_.begin() && x < area->left && x - std::prev(area)->right < area->left - x)
        --area; // in the gap that a float makes, closer to the text left of it
    // Of a space that goes over the edge of the region, the end behind it is shown at the edge.
    const Emu left = isRight_ && area->right > edge_ ? shown(area->left) : area->left;
    const Emu right = !isRight_ && area->left < edge_ ? shown(area->right) : area->right;
    const CaretUnit& unit = units_[area->unit];
    return caretAt(x - left > right - x ? rightOf(unit) : leftOf(unit));
}

Caret Geometry::LineView::end(bool isLast) const {
    CaretStop result{isLast ? 0U : std::numeric_limits<std::uint32_t>::max(), Affinity::After, 0};
    const auto offer = [&](std::uint32_t offset, Affinity affinity) {
        if (isPlace(offset) && (isLast ? offset >= result.offset : offset < result.offset))
            result = {offset, affinity, 0};
    };
    for (const CaretUnit& unit : units_) {
        offer(unit.begin, Affinity::After);
        offer(unit.end, Affinity::Before);
    }
    const bool isNone = isLast ? result.offset < line_.begin : result.offset > line_.end;
    return caretAt(units_.empty() || isNone ? CaretStop{line_.begin, Affinity::After, 0} : result);
}

Caret Geometry::LineView::caretAt(const CaretStop& stop) const {
    std::uint32_t offset = content_.map.toModel(stop.offset);
    if (stop.affinity == Affinity::Before && content_.map.toDisplay(offset) != stop.offset)
        offset = content_.map.toModel(stop.offset, Side::After);
    return placeOf({{fragment_.block, offset}, stop.affinity});
}

PageRect Geometry::LineView::caretRect(const Found& found) const {
    Emu top = top_, bottom = top_ + line_.height;
    if (found.text) {
        const Emu baseline = top_ + line_.baseline;
        const Emu ascent = std::max(top, baseline - found.text->ascent);
        const Emu descent = std::min(bottom, baseline + found.text->descent);
        if (ascent < descent) {
            top = ascent;
            bottom = descent;
        }
    }
    return {page_, {shown(found.x), top, 0, bottom - top}};
}

void Geometry::LineView::select(std::uint32_t begin, std::uint32_t end, bool isOver,
                                std::vector<PageRect>& rects) const {
    const std::size_t first = rects.size();
    const auto add = [&](Emu left, Emu right) {
        if (left >= right)
            return;
        if (rects.size() > first && rects.back().rect.x + rects.back().rect.width == left)
            rects.back().rect.width += right - left;
        else
            rects.push_back({page_, {left, top_, right - left, line_.height}});
    };
    const bool isLast = line_.end == content_.text.size() && !isBrokenAtEnd();
    const bool hasBreak =
        isLast ? isOver : !isWrapped(line_, content_) && begin < line_.end && end >= line_.end;
    const Emu width = hasBreak ? line_.height / 4 : 0;
    const Emu start = placed_.origin.x + line_.start;
    const Emu last = areas_.empty() ? start : shown(isRight_ ? areas_.front().left : areas_.back().right);
    if (isRight_)
        add(last - width, last);
    for (const Area& area : areas_)
        if (units_[area.unit].begin < end && units_[area.unit].end > begin)
            add(shown(area.left), shown(area.right));
    if (!isRight_)
        add(last, last + width);
}

bool Geometry::LineView::isBrokenAtEnd() const {
    return line_.end > line_.begin && !line_.endsPage && isBreak(content_.text[line_.end - 1]);
}

void Geometry::LineView::addUnits() {
    std::uint32_t covered = line_.begin;
    for (const LinePart& part : line_.parts) {
        if (part.kind == LinePart::Kind::Label)
            continue;
        covered = std::max(covered, part.end);
        const Emu left = placed_.origin.x + part.x, right = left + part.width;
        if (part.kind != LinePart::Kind::Text) {
            units_.push_back({part.begin, part.end, left, right, isRight_});
            continue;
        }
        const std::vector<PlacedCluster>& clusters = part.glyphs.clusters;
        for (std::size_t i = 0; i < clusters.size(); ++i)
            units_.push_back({clusters[i].begin, 0, left + clusters[i].x,
                              i + 1 < clusters.size() ? left + clusters[i + 1].x : right,
                              clusters[i].rightToLeft, 0, &part.glyphs});
    }
    // A page break at the end of the paragraph has no line behind it, so its two sides are here.
    if (line_.endsPage && line_.end == content_.text.size()) {
        const Emu x = units_.empty() ? placed_.origin.x + line_.start
                      : isRight_     ? units_.front().left
                                     : units_.back().right;
        units_.insert(isRight_ ? units_.begin() : units_.end(), {covered, line_.end, x, x, isRight_});
        covered = line_.end;
    }
    for (std::size_t i = 0; i < units_.size(); ++i)
        units_[i].order = i;
    std::ranges::sort(units_, {}, &CaretUnit::begin);
    for (std::size_t i = 0; i < units_.size(); ++i)
        units_[i].end = i + 1 < units_.size() ? units_[i + 1].begin : covered;
}

void Geometry::LineView::joinUnits() {
    // The first unit of each group, in the order of the text.
    std::vector<std::size_t> groups;
    for (std::size_t i = 0; i < units_.size(); ++i)
        if (i == 0 || isPlace(units_[i].begin))
            groups.push_back(i);
    std::vector<CaretUnit> joined;
    std::vector<std::pair<std::size_t, Area>> areas; // by their order
    joined.reserve(groups.size());
    for (std::size_t i = 0; i < groups.size(); ++i) {
        const auto first = units_.begin() + static_cast<std::ptrdiff_t>(groups[i]);
        const auto last = i + 1 < groups.size() ? units_.begin() + static_cast<std::ptrdiff_t>(groups[i + 1])
                                                : units_.end();
        CaretUnit unit = *first;
        unit.end = std::prev(last)->end;
        for (auto each = first; each != last; ++each)
            unit.isRight = unit.isRight == each->isRight ? unit.isRight : isRight_;
        std::sort(first, last, [](const CaretUnit& a, const CaretUnit& b) { return a.order < b.order; });
        std::size_t order = first->order;
        const std::size_t own = areas.size();
        for (auto each = first; each != last; ++each, ++order) {
            if (each == first || each->order != order)
                areas.push_back({each->order, {each->order, each->left, each->right, each == first}});
            areas.back().second.right = each->right;
            order = each->order;
        }
        unit.order = first->order;
        unit.left = areas[own].second.left;
        unit.right = areas[own].second.right;
        for (std::size_t k = own; k < areas.size(); ++k)
            areas[k].second.unit = unit.order; // its index is known when all are in order
        joined.push_back(unit);
    }
    std::ranges::sort(joined, {}, &CaretUnit::order);
    std::ranges::sort(areas, {}, &std::pair<std::size_t, Area>::first);
    for (auto& [order, area] : areas) {
        const auto unit = std::ranges::lower_bound(joined, area.unit, {}, &CaretUnit::order);
        area.unit = static_cast<std::size_t>(unit - joined.begin());
        areas_.push_back(area);
    }
    units_ = std::move(joined);
}

void Geometry::LineView::chooseSides() {
    const std::size_t count = units_.size();
    isOfLeft_.assign(count + 1, false);
    if (count == 0)
        return;
    std::vector<std::size_t> places(count); // from left to right, in the order of the text
    for (std::size_t i = 0; i < count; ++i)
        places[i] = i;
    std::ranges::sort(places, {}, [this](std::size_t i) { return units_[i].begin; });
    std::vector<std::size_t> ranks(count);
    for (std::size_t i = 0; i < count; ++i)
        ranks[places[i]] = i;

    std::vector<bool> isChosen(count + 1, false);
    const auto choose = [&](std::size_t stop, bool isOfLeft) {
        while (!isChosen[stop]) {
            isChosen[stop] = true;
            isOfLeft_[stop] = isOfLeft;
            const std::size_t unit = isOfLeft ? stop - 1 : stop;
            const bool isEnd = isOfLeft != units_[unit].isRight; // of the unit, in the text
            const std::size_t rank = ranks[unit];
            if (isEnd ? rank + 1 == count : rank == 0)
                return;
            // The unit that meets this one in the text, and the side of it where that is.
            const std::size_t other = places[isEnd ? rank + 1 : rank - 1];
            const bool isAtRight = isEnd == units_[other].isRight;
            stop = isAtRight ? other + 1 : other;
            isOfLeft = !isAtRight;
            if (stop == (isOfLeft ? 0 : count))
                return;
        }
    };
    choose(0, false);
    choose(count, true);
    for (std::size_t i = 1; i < count; ++i)
        choose(i, true);
}

} // namespace de
