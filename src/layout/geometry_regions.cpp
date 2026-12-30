#include "layout/geometry_regions.h"

#include "core/commands/table_grid.h"
#include "core/edit/block_path.h"
#include "layout/line_view.h"

#include <algorithm>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>

namespace de {

// ---- The regions of a page ----

namespace {

// How far a place is from this stretch.
Emu distanceTo(Emu from, Emu length, Emu place) {
    return std::max({from - place, place - (from + length), Emu{0}});
}

} // namespace

Geometry::Regions::Regions(const LayoutState& state, std::size_t page)
    : page_(*state.pages[page]), index_(page), hasText_(page_.cells.size(), false) {
    for (const PlacedFragment& item : page_.items)
        if (item.fragment->content)
            for (std::uint32_t cell = item.cell; cell != noCell; cell = page_.cells[cell].around)
                hasText_[cell] = true;
}

std::vector<Geometry::Regions::Piece> Geometry::Regions::piecesOf(std::size_t column,
                                                                  std::uint32_t region) const {
    std::vector<Piece> result;
    for (std::size_t i = 0; i < page_.items.size(); ++i) {
        const PlacedFragment& item = page_.items[i];
        if (item.cell != region || item.inColumn != column || !item.fragment->content ||
            item.region != RegionKind::Body)
            continue;
        for (std::size_t j = 0; j < item.fragment->lines.size(); ++j) {
            const PlacedLine& line = item.fragment->lines[j];
            const Emu top = item.origin.y + line.y;
            result.push_back({top, top + line.line->height, LineAt{index_, i, j}});
        }
    }
    for (std::uint32_t i = 0; i < page_.cells.size(); ++i)
        if (const CellBox& cell = page_.cells[i]; cell.around == region && cell.inColumn == column &&
                                                  !cell.isRepeated && cell.region == RegionKind::Body)
            result.push_back({cell.rect.y, cell.rect.y + cell.rect.height, {}, i});
    return result;
}

Emu Geometry::Regions::sideways(const Piece& piece, Emu x) const {
    if (piece.cell == noCell)
        return 0; // a line is as wide as its region
    const Rect& rect = page_.cells[piece.cell].rect;
    return distanceTo(rect.x, rect.width, x);
}

std::size_t Geometry::Regions::columnAt(Point point) const {
    std::size_t best = 0;
    std::pair<Emu, Emu> distance;
    for (std::size_t i = 0; i < page_.columns.size(); ++i) {
        const Rect& rect = page_.columns[i].rect;
        const std::pair away{distanceTo(rect.y, rect.height, point.y),
                             distanceTo(rect.x, rect.width, point.x)};
        const bool isBelow = page_.columns[i].band != page_.columns[best].band && rect.y <= point.y;
        if (i == 0 || away < distance || (isBelow && away.first == distance.first)) {
            best = i;
            distance = away;
        }
    }
    return best;
}

std::optional<Geometry::LineAt> Geometry::Regions::closest(std::size_t column, Point point) const {
    for (std::uint32_t region = noCell;;) {
        std::optional<Piece> best;
        std::pair<Emu, Emu> distance;
        for (const Piece& each : piecesOf(column, region)) {
            if (each.cell != noCell && !hasText_[each.cell])
                continue;
            const std::pair away{distanceTo(each.top, each.bottom - each.top, point.y),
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

std::optional<Geometry::Regions::Piece> Geometry::Regions::beyond(std::size_t column, std::uint32_t region,
                                                                  std::optional<Emu> from, bool isDown,
                                                                  Emu x) const {
    std::optional<Piece> best;
    std::pair<Emu, Emu> distance;
    for (const Piece& each : piecesOf(column, region)) {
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

// ---- Questions ----

std::optional<Caret> Geometry::hitTest(std::size_t page, Point point, RegionKind region, StoryId note) const {
    const auto& pages = state_.pages;
    if (page >= pages.size())
        return std::nullopt;
    if (region == RegionKind::Note) {
        if (const PlacedNote* closest = note == StoryId{} ? closestNote(*pages[page], point) : nullptr)
            note = closest->story;
        const std::optional<Alone> alone = noteAlone(note, page);
        if (!alone)
            return std::nullopt;
        const auto there = std::ranges::min_element(
            alone->pages, {}, [page](std::size_t each) { return each > page ? each - page : page - each; });
        const bool isBefore = page < alone->pages.front();
        if (isBefore || page > alone->pages.back()) { // a drag that has left the note behind
            const Caret end =
                Geometry(alone->state).moveCaret({}, isBefore ? Move::DocumentStart : Move::DocumentEnd);
            return end.position.block == BlockId{} ? std::nullopt : std::optional(end);
        }
        return Geometry(alone->state).hitTest(static_cast<std::size_t>(there - alone->pages.begin()), point);
    }
    if (region != RegionKind::Body) {
        const std::optional<Alone> alone = aloneAt(page, region, false);
        return alone ? Geometry(alone->state).hitTest(0, {point.x, std::min(point.y, alone->end - 1)})
                     : std::nullopt;
    }
    const Regions regions(state_, page);
    const std::size_t column = regions.columnAt(point);
    std::optional<LineAt> closest = regions.closest(column, point);
    // Without text in this column, the last line before it, or the next one.
    bool isBack = true;
    const auto offer = [&](std::size_t other, std::size_t item) {
        const PlacedFragment& placed = pages[other]->items[item];
        const bool isBefore = std::pair(other, std::size_t{placed.inColumn}) < std::pair(page, column);
        if (!closest && isBefore == isBack && placed.fragment->content && !placed.isRepeated &&
            placed.region == RegionKind::Body)
            closest = LineAt{other, item, isBack ? placed.fragment->lines.size() - 1 : 0};
    };
    for (std::size_t other = page + 1; !closest && other-- > 0;)
        for (std::size_t item = pages[other]->items.size(); item-- > 0;)
            offer(other, item);
    isBack = false;
    for (std::size_t other = page; !closest && other < pages.size(); ++other)
        for (std::size_t item = 0; item < pages[other]->items.size(); ++item)
            offer(other, item);
    if (!closest)
        return std::nullopt;
    return shown(LineView(state_, *closest).hit(point.x));
}

std::vector<PageRect> Geometry::cellRects(const SelectedCells& selected, std::size_t outermost,
                                          std::size_t first, std::size_t last) const {
    std::unordered_set<const Cell*> cells;
    for (const Ref<Cell>& cell : selected.cells)
        cells.insert(cell.get());
    const std::vector<Ref<Row>>& rows = selected.area.table->rows;
    // Over several pages, each row has a box of its own for a merged cell. By the first column, the merge
    // that was looked up last, since the way up to its start can be long.
    struct Merge {
        std::size_t start = 0, end = 0;
        bool isSelected = false;
    };
    std::unordered_map<std::uint32_t, Merge> merges;
    const auto isSelected = [&](const CellBox& box) {
        Merge& merge = merges[box.column];
        if (box.row < merge.start || box.row >= merge.end) {
            // How many cells are before it; all of them if a file is so wrong that there is none.
            const auto cellAt = [&](std::size_t row) {
                const std::vector<Place> places = placesOf(*rows[row]);
                const auto place = std::ranges::find(places, box.column, &Place::column);
                return static_cast<std::size_t>(place - places.begin());
            };
            merge = {box.row, std::size_t{box.row} + 1, false};
            if (const std::size_t cell = cellAt(box.row); cell < rows[box.row]->cells.size())
                std::tie(merge.start, merge.end) = mergedRows(rows, box.row, cell);
            const std::vector<Ref<Cell>>& start = rows[merge.start]->cells;
            if (const std::size_t cell = cellAt(merge.start); cell < start.size())
                merge.isSelected = cells.contains(start[cell].get());
        }
        return merge.isSelected;
    };

    std::vector<PageRect> result;
    const LeafTable& table = state_.leaves->tables[outermost];
    for (std::size_t page = std::max(firstPageOf(table.first), first);
         page < std::min(state_.pages.size(), last); ++page) {
        for (const CellBox& box : state_.pages[page]->cells)
            if (box.table == selected.area.table->id && !box.isRepeated && isSelected(box))
                result.push_back({page, box.rect});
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

Emu Geometry::xInColumn(std::size_t page, std::size_t column, Emu wantedX) const {
    const std::vector<BodyColumn>& columns = state_.pages[page]->columns;
    if (column >= columns.size())
        return wantedX;
    const BodyColumn* from = &columns[column];
    for (const BodyColumn& each : columns)
        if (each.band == columns[column].band && distanceTo(each.rect.x, each.rect.width, wantedX) <
                                                     distanceTo(from->rect.x, from->rect.width, wantedX))
            from = &each;
    return columns[column].rect.x + wantedX - from->rect.x;
}

std::optional<Geometry::LineAt> Geometry::lineBeyond(LineAt at, bool isDown, Emu wantedX) const {
    std::size_t page = at.page;
    const PlacedFragment& item = state_.pages[page]->items[at.item];
    const PlacedLine& line = item.fragment->lines[at.line];
    std::uint32_t region = item.cell;
    std::size_t column = item.inColumn;
    std::optional<Emu> from = item.origin.y + line.y + (isDown ? line.line->height : 0);
    // Through all that is on the way, also cells without text.
    for (;;) {
        const Regions regions(state_, page);
        if (const auto next =
                regions.beyond(column, region, from, isDown, xInColumn(page, column, wantedX))) {
            if (next->cell == noCell)
                return next->line;
            region = next->cell;
            from.reset();
            continue;
        }
        if (region == noCell) { // a cell that goes on is closest to the place there too
            from.reset();
            if (isDown ? column + 1 < regions.columns() : column > 0) {
                column = isDown ? column + 1 : column - 1;
                continue;
            }
            if (isDown ? page + 1 == state_.pages.size() : page == 0)
                return std::nullopt;
            page = isDown ? page + 1 : page - 1;
            column = isDown ? 0 : Regions(state_, page).columns() - 1;
            continue;
        }
        const CellBox& cell = state_.pages[page]->cells[region];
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
        const Emu x = xInColumn(line->page, state_.pages[line->page]->items[line->item].inColumn, wantedX);
        // In a field that goes over several lines, the closest end can be back where the caret comes from.
        for (const Caret& next : {view.hit(x), view.end(!isDown)}) {
            const std::optional<LineAt> there = lineOf(next);
            if (there && isShown(next) &&
                (next.position.block != caret.position.block || (isDown ? *there > *at : *there < *at)))
                return next;
        }
    }
    return caret;
}

} // namespace de
