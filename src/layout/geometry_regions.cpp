#include "layout/geometry_regions.h"

#include "core/commands/table_grid.h"
#include "core/edit/block_path.h"
#include "layout/line_view.h"

#include <algorithm>
#include <tuple>
#include <utility>
#include <variant>

namespace de {

// ---- The regions of a page ----

Geometry::Regions::Regions(const LayoutState& state, std::size_t page)
    : page_(*state.pages[page]), index_(page), hasText_(page_.cells.size(), false) {
    for (const PlacedFragment& item : page_.items)
        if (item.fragment->content && !item.isRepeated)
            for (std::uint32_t cell = item.cell; cell != noCell; cell = page_.cells[cell].around)
                hasText_[cell] = true;
}

std::vector<Geometry::Regions::Piece> Geometry::Regions::piecesOf(std::uint32_t region) const {
    std::vector<Piece> result;
    for (std::size_t i = 0; i < page_.items.size(); ++i) {
        const PlacedFragment& item = page_.items[i];
        if (item.cell != region || !item.fragment->content || item.isRepeated)
            continue;
        for (std::size_t j = 0; j < item.fragment->lines.size(); ++j) {
            const PlacedLine& line = item.fragment->lines[j];
            const Emu top = item.origin.y + line.y;
            result.push_back({top, top + line.line->height, LineAt{index_, i, j}});
        }
    }
    for (std::uint32_t i = 0; i < page_.cells.size(); ++i)
        if (const CellBox& cell = page_.cells[i]; cell.around == region && !cell.isRepeated)
            result.push_back({cell.rect.y, cell.rect.y + cell.rect.height, {}, i});
    return result;
}

Emu Geometry::Regions::sideways(const Piece& piece, Emu x) const {
    if (piece.cell == noCell)
        return 0; // a line is as wide as its region
    const Rect& rect = page_.cells[piece.cell].rect;
    return std::max({rect.x - x, x - (rect.x + rect.width), Emu{0}});
}

std::optional<Geometry::LineAt> Geometry::Regions::closest(Point point) const {
    for (std::uint32_t region = noCell;;) {
        std::optional<Piece> best;
        std::pair<Emu, Emu> distance;
        for (const Piece& each : piecesOf(region)) {
            if (each.cell != noCell && !hasText_[each.cell])
                continue;
            const std::pair away{std::max({each.top - point.y, point.y - each.bottom, Emu{0}}),
                                 sideways(each, point.x)};
            // Of two that meet there, the later one, if it does not only begin below.
            const bool isLater =
                each.top <= point.y && (each.cell == noCell || page_.cells[each.cell].rect.x <= point.x);
            if (!best || away < distance || (away == distance && isLater)) {
                best = each;
                distance = away;
            }
        }
        if (!best)
            return std::nullopt;
        if (best->cell == noCell)
            return best->line;
        region = best->cell;
    }
}

std::optional<Geometry::Regions::Piece>
Geometry::Regions::beyond(std::uint32_t region, std::optional<Emu> from, bool isDown, Emu x) const {
    std::optional<Piece> best;
    std::pair<Emu, Emu> distance;
    for (const Piece& each : piecesOf(region)) {
        // One without height would be beyond itself.
        if (each.bottom <= each.top || (from && (isDown ? each.top < *from : each.bottom > *from)))
            continue;
        const std::pair away{isDown ? each.top : -each.bottom, sideways(each, x)};
        if (!best || away < distance) {
            best = each;
            distance = away;
        }
    }
    return best;
}

std::optional<std::uint32_t> Geometry::Regions::same(const CellBox& cell) const {
    const auto found = std::ranges::find_if(page_.cells, [&cell](const CellBox& each) {
        return !each.isRepeated && each.table == cell.table && each.row == cell.row &&
               each.column == cell.column;
    });
    return found == page_.cells.end()
               ? std::nullopt
               : std::optional(static_cast<std::uint32_t>(found - page_.cells.begin()));
}

// ---- Questions ----

std::optional<Caret> Geometry::hitTest(std::size_t page, Point point) const {
    const auto& pages = state_.pages;
    if (page >= pages.size())
        return std::nullopt;
    std::optional<LineAt> closest = Regions(state_, page).closest(point);
    // Without text on this page, the last line before it, or the next one.
    const auto offer = [&](std::size_t other, std::size_t item) {
        const PlacedFragment& placed = pages[other]->items[item];
        if (!closest && placed.fragment->content && !placed.isRepeated)
            closest = LineAt{other, item, other < page ? placed.fragment->lines.size() - 1 : 0};
    };
    for (std::size_t other = page; !closest && other-- > 0;)
        for (std::size_t item = pages[other]->items.size(); item-- > 0;)
            offer(other, item);
    for (std::size_t other = page + 1; !closest && other < pages.size(); ++other)
        for (std::size_t item = 0; item < pages[other]->items.size(); ++item)
            offer(other, item);
    if (!closest)
        return std::nullopt;
    return LineView(state_, *closest).hit(point.x);
}

std::vector<PageRect> Geometry::cellRects(const TableArea& area, std::size_t outermost, std::size_t first,
                                          std::size_t last) const {
    std::vector<PageRect> result;
    const LeafTable& table = state_.leaves->tables[outermost];
    for (std::size_t page = std::max(firstPageOf(table.first), first);
         page < std::min(state_.pages.size(), last); ++page) {
        for (const CellBox& cell : state_.pages[page]->cells)
            if (cell.table == area.table->id && !cell.isRepeated && cell.row < area.endRow &&
                cell.row + cell.rows > area.firstRow && cell.column < area.endColumn &&
                cell.column + cell.columns > area.firstColumn)
                result.push_back({page, cell.rect});
        if (state_.reach[page].end >= table.end)
            break;
    }
    return result;
}

std::optional<Selection> Geometry::cellBeside(const Position& position, bool isNext) const {
    const std::optional<BlockPath> path = findNode(state_.document, position.block);
    if (!path)
        return std::nullopt;
    const auto innermost = std::ranges::find_if(path->levels, [](const BlockPath::Level& level) {
        return std::holds_alternative<Ref<Table>>(level.node);
    });
    if (innermost - path->levels.begin() < 2 || innermost == path->levels.end())
        return std::nullopt;
    const std::vector<Ref<Row>>& rows = std::get<Ref<Table>>(innermost->node)->rows;
    std::size_t row = std::prev(innermost)->index, cell = std::prev(innermost, 2)->index;
    do {
        if (isNext) {
            for (++cell; row < rows.size() && cell >= rows[row]->cells.size(); cell = 0)
                ++row;
        } else {
            while (cell == 0 && row > 0)
                cell = rows[--row]->cells.size();
            if (cell-- == 0)
                return std::nullopt;
        }
        if (row >= rows.size())
            return std::nullopt;
    } while (row > 0 && continues(*rows[row]->cells[cell]));

    std::optional<Selection> result;
    const auto add = [&result](const auto& again, const BlockList& blocks) -> void {
        for (const Block& block : blocks) {
            if (const auto* paragraph = std::get_if<Ref<Paragraph>>(&block)) {
                if (!result)
                    result = Selection{{(*paragraph)->id, 0}, {}};
                result->head = {(*paragraph)->id, static_cast<std::uint32_t>((*paragraph)->text.size())};
            } else if (const auto* table = std::get_if<Ref<Table>>(&block)) {
                for (const Ref<Row>& inner : (*table)->rows)
                    for (const Ref<Cell>& each : inner->cells)
                        again(again, each->children);
            } else if (const auto* wrapper = std::get_if<Ref<Wrapper>>(&block)) {
                again(again, (*wrapper)->children);
            } else if (const auto* field = std::get_if<Ref<FieldBlock>>(&block)) {
                again(again, (*field)->children);
            }
        }
    };
    add(add, rows[row]->cells[cell]->children);
    return result;
}

// ---- Up and down ----

std::optional<Geometry::LineAt> Geometry::lineBeyond(LineAt at, bool isDown, Emu wantedX) const {
    std::size_t page = at.page;
    const PlacedFragment& item = state_.pages[page]->items[at.item];
    const PlacedLine& line = item.fragment->lines[at.line];
    std::uint32_t region = item.cell;
    std::optional<Emu> from = item.origin.y + line.y + (isDown ? line.line->height : 0);
    // Through all that is on the way, also cells without text.
    for (;;) {
        const Regions regions(state_, page);
        if (const auto next = regions.beyond(region, from, isDown, wantedX)) {
            if (next->cell == noCell)
                return next->line;
            region = next->cell;
            from.reset();
            continue;
        }
        const bool hasPage = isDown ? page + 1 < state_.pages.size() : page > 0;
        const std::size_t other = isDown ? page + 1 : page - 1;
        if (region == noCell) {
            if (!hasPage)
                return std::nullopt;
            page = other;
            from.reset();
            continue;
        }
        const CellBox& cell = state_.pages[page]->cells[region];
        const auto rest = hasPage ? Regions(state_, other).same(cell) : std::nullopt;
        if (rest) { // the cell goes on there
            page = other;
            region = *rest;
            from.reset();
            continue;
        }
        from = isDown ? cell.rect.y + cell.rect.height : cell.rect.y;
        region = cell.around;
    }
}

Caret Geometry::moveToLine(const Caret& caret, bool isDown, Emu wantedX) const {
    const std::optional<LineAt> at = lineOf(caret);
    if (!at)
        return caret;
    for (auto line = lineBeyond(*at, isDown, wantedX); line; line = lineBeyond(*line, isDown, wantedX)) {
        const LineView view(state_, *line);
        // In a field that goes over several lines, the closest end can be back where the caret comes from.
        for (const Caret& next : {view.hit(wantedX), view.end(!isDown)}) {
            const std::optional<LineAt> there = lineOf(next);
            if (there &&
                (next.position.block != caret.position.block || (isDown ? *there > *at : *there < *at)))
                return next;
        }
    }
    return caret;
}

} // namespace de
