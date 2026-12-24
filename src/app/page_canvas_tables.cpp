// The part of PageCanvas that selects parts of tables, and moves the borders of their columns with the mouse.
#include "app/page_canvas.h"
#include "core/commands/table_format.h"
#include "core/commands/table_grid.h"
#include "core/commands/text.h"
#include "core/edit/block_path.h"
#include "core/style/resolver.h"

#include <QPainter>
#include <QPalette>
#include <QPen>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <utility>
#include <variant>
#include <vector>

namespace de {

namespace {

// In logical pixels at any zoom, since the hand is as steady at each.
constexpr double nearBorder = 4, besideTable = 20, aboveTable = 5;

Ref<Table> findTable(const Document& document, BlockId id) {
    const std::optional<BlockPath> path = findNode(document, id);
    const auto* table = path ? std::get_if<Ref<Table>>(&path->levels.front().node) : nullptr;
    return table ? *table : nullptr;
}

// How wide the columns are as the page shows them. Where no cell of the page ends at a column's edge, the
// grid says how the place between the known edges is shared.
std::vector<Emu> shownWidths(const PageLayout& page, const Table& table, bool isRightToLeft) {
    std::vector<std::optional<Emu>> edges(table.grid.size() + 1);
    for (const CellBox& box : page.cells) {
        if (box.table != table.id || box.column + box.columns >= edges.size())
            continue;
        const Emu left = box.rect.x, right = box.rect.x + box.rect.width;
        edges[box.column] = isRightToLeft ? -right : left;
        edges[box.column + box.columns] = isRightToLeft ? -left : right;
    }
    std::vector<Emu> widths = ColumnWidths(table.grid).all();
    const auto isKnown = [](const std::optional<Emu>& edge) { return edge.has_value(); };
    auto from = std::ranges::find_if(edges, isKnown);
    while (from != edges.end()) {
        const auto to = std::find_if(from + 1, edges.end(), isKnown);
        if (to == edges.end())
            break;
        const auto first = widths.begin() + (from - edges.begin()),
                   last = widths.begin() + (to - edges.begin());
        const std::vector<Emu> own(first, last);
        const Emu room = std::max<Emu>(to->value_or(0) - from->value_or(0), 1);
        const bool isEmpty = std::accumulate(first, last, Emu{0}) <= 0;
        std::ranges::copy(isEmpty ? equalParts(room, own.size()) : scaledTo(own, room), first);
        from = to;
    }
    for (Emu& width : widths)
        width = std::max<Emu>(width, 1);
    return widths;
}

} // namespace

// ---- Selecting ----

void PageCanvas::selectInTable(TablePart part) {
    endComposition();
    std::optional<TableArea> area = touchedArea(session_.editor().document(), session_.editor().selection());
    if (!area)
        return;
    if (part != TablePart::Columns) {
        area->firstColumn = 0;
        area->endColumn = area->table->grid.size();
    }
    if (part != TablePart::Rows) {
        area->firstRow = 0;
        area->endRow = area->table->rows.size();
    }
    if (const std::optional<Selection> all = selectionOver(*area))
        select(all->anchor, {all->head, Affinity::Before}, false);
}

// The place is in no cell, but close to one: left of a row, or above a column.
std::optional<PageCanvas::CellBeside> PageCanvas::cellBesidePointer(QPointF at) const {
    const LayoutState& state = session_.layout().state();
    const Place place = placeAt(at);
    if (place.page >= state.pages.size())
        return {};
    std::optional<CellBeside> result;
    for (const CellBox& box : state.pages[place.page]->cells) {
        const QRectF area = toViewport(place.page, box.rect);
        if (area.contains(at))
            return {};
        if (!isHere(place.page, box.region) || box.isRepeated || box.around != noCell)
            continue;
        const bool isAcross = at.x() >= area.left() && at.x() < area.right();
        const bool isDown = at.y() >= area.top() && at.y() < area.bottom();
        if (isDown && at.x() < area.left() && at.x() >= area.left() - besideTable)
            result = CellBeside{box, TablePart::Rows};
        else if (isAcross && at.y() < area.top() && at.y() >= area.top() - aboveTable)
            result = CellBeside{box, TablePart::Columns};
    }
    return result;
}

bool PageCanvas::selectBesidePointer(QPointF at) {
    const std::optional<CellBeside> found = cellBesidePointer(at);
    if (!found)
        return false;
    const Ref<Table> table = findTable(session_.editor().document(), found->cell.table);
    if (!table)
        return false;
    endComposition();
    const CellBox& cell = found->cell;
    const bool isRow = found->part == TablePart::Rows;
    const std::optional<Selection> all =
        isRow
            ? selectionOver({table, cell.row, std::min<std::size_t>(cell.row + cell.rows, table->rows.size()),
                             0, table->grid.size()})
            : selectionOver({table, 0, table->rows.size(), cell.column, cell.column + cell.columns});
    if (!all)
        return false;
    select(all->anchor, {all->head, Affinity::Before}, false);
    return true;
}

// ---- Moving the borders of columns ----

// The innermost and closest one, but not that at the start of the table, which stays.
std::optional<PageCanvas::ColumnBorder> PageCanvas::columnBorderAt(QPointF at) const {
    if (isPainting() || isComposing())
        return {};
    const LayoutState& state = session_.layout().state();
    const Place place = placeAt(at);
    if (place.page >= state.pages.size())
        return {};
    struct Edge {
        const CellBox* cell;
        bool isLeft;
    };
    std::optional<Edge> found;
    double closest = nearBorder;
    for (const CellBox& box : state.pages[place.page]->cells) {
        const QRectF area = toViewport(place.page, box.rect);
        if (!isHere(place.page, box.region) || box.isRepeated || at.y() < area.top() ||
            at.y() >= area.bottom())
            continue;
        for (const bool isLeft : {true, false}) {
            const double distance = std::abs(at.x() - (isLeft ? area.left() : area.right()));
            if (distance > closest)
                continue;
            closest = distance;
            found = Edge{&box, isLeft};
        }
    }
    const Document& document = session_.editor().document();
    if (!found)
        return {};
    const auto& [cell, isLeft] = *found;
    const Ref<Table> table = findTable(document, cell->table);
    if (!table)
        return {};
    const bool isRightToLeft = StyleResolver().table(document, table->props).rightToLeft.value_or(false);
    const std::size_t index = isLeft != isRightToLeft ? cell->column : cell->column + cell->columns;
    if (index == 0 || index > table->grid.size())
        return {};
    return ColumnBorder{place.page, table, index, isRightToLeft,
                        isLeft ? cell->rect.x : cell->rect.x + cell->rect.width};
}

bool PageCanvas::startPulling(QPointF at) {
    const std::optional<ColumnBorder> border = columnBorderAt(at);
    if (!border)
        return false;
    const Table& table = *border->table;
    Pulling pull{
        *border, at,
        0,       shownWidths(*session_.layout().state().pages[border->page], table, border->isRightToLeft),
        0,       0};
    const std::vector<Emu> least = leastColumnWidths(session_.editor().document(), table);
    // The column before the border grows as the next one shrinks; behind the last one the table does.
    const std::size_t before = border->index - 1;
    pull.least = std::min<Emu>(least[before] - pull.widths[before], 0);
    const Emu all = std::accumulate(pull.widths.begin(), pull.widths.end(), Emu{0});
    pull.most =
        border->index < least.size() ? pull.widths[border->index] - least[border->index] : maxLength - all;
    pull.most = std::max<Emu>(pull.most, 0);
    pulling_ = std::move(pull);
    return true;
}

void PageCanvas::pullTo(QPointF at) {
    if (!pulling_)
        return;
    const Emu moved = fromPoints((at.x() - pulling_->from.x()) / scale());
    pulling_->moved =
        std::clamp(pulling_->border.isRightToLeft ? -moved : moved, pulling_->least, pulling_->most);
    viewport()->update();
}

void PageCanvas::finishPulling() {
    const std::optional<Pulling> pull = std::exchange(pulling_, {});
    if (!pull)
        return;
    viewport()->update(); // without the line
    if (pull->moved == 0) {
        press(pull->from, Unit::Character); // it was a click
        return;
    }
    const Ref<Table>& table = pull->border.table; // of this version: a change ends the pull
    std::vector<Emu> widths = pull->widths;
    widths[pull->border.index - 1] += pull->moved;
    if (pull->border.index < widths.size())
        widths[pull->border.index] -= pull->moved;
    const std::optional<Selection> all = selectionOver({table, 0, table->rows.size(), 0, table->grid.size()});
    if (!all)
        return;
    run(
        [&](const EditContext& now) -> Result<Transaction> {
            Result<Transaction> made = setColumnWidths({now.document, *all, now.tracking, now.author,
                                                        now.clock, now.ids, now.typingProps, now.wallClock},
                                                       widths);
            if (made.ok() && !made.value().steps.empty()) {
                Transaction result = std::move(made).value();
                result.selectionAfter = now.selection; // the caret can be anywhere
                return result;
            }
            return made;
        },
        affinity_, false);
}

void PageCanvas::drawPulling(QPainter& painter) {
    if (!pulling_)
        return;
    const auto& [border, from, moved, widths, least, most] = *pulling_;
    const QRectF page = pageRect(border.page);
    const Rect place{border.x + (border.isRightToLeft ? -moved : moved), 0, 0, 0};
    const double x = snapped(toViewport(border.page, place).left());
    painter.setPen(QPen(palette().color(QPalette::Active, QPalette::Highlight).darker(130), 1, Qt::DashLine));
    painter.drawLine(QPointF(x, page.top()), QPointF(x, page.bottom()));
}

} // namespace de
