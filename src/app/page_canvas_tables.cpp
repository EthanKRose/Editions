// The part of PageCanvas that selects parts of tables, and moves the borders of their columns with the mouse.
#include "app/page_canvas.h"
#include "core/commands/table_format.h"
#include "core/commands/table_grid.h"
#include "core/commands/text.h"
#include "core/edit/block_path.h"
#include "core/style/resolver.h"

#include <QApplication>
#include <QPainter>
#include <QPalette>
#include <QPen>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <optional>
#include <tuple>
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

// How wide the columns are in this column of the page, where the table can also be beside itself. Where no
// cell of the page ends at a column's edge, the grid says how the place between the known edges is shared.
std::vector<Emu> shownWidths(const PageLayout& page, std::uint32_t inColumn, const Table& table,
                             bool isRightToLeft) {
    std::vector<std::optional<Emu>> edges(table.grid.size() + 1);
    for (const CellBox& box : page.cells) {
        if (box.table != table.id || box.inColumn != inColumn || box.column + box.columns >= edges.size())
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

// Of the columns of a page that show these cells, that which is closest to x. The strip beside a row belongs
// to the column that the row is in.
template <class IsOne, class AreaOf>
std::uint32_t closestColumn(const PageLayout& page, double x, double strip, const IsOne& isOne,
                            const AreaOf& areaOf) {
    std::uint32_t result = 0;
    std::optional<double> best;
    for (const CellBox& box : page.cells) {
        if (!isOne(box))
            continue;
        const QRectF area = areaOf(box.rect);
        const double away = std::max({area.left() - strip - x, x - area.right(), 0.0});
        if (!best || away < *best || (away == *best && box.inColumn > result)) {
            result = box.inColumn;
            best = away;
        }
    }
    return result;
}

// The rows or columns that a cell is in, up to but not including the second.
std::pair<std::size_t, std::size_t> linesOf(const CellBox& cell, PageCanvas::TablePart part) {
    return part == PageCanvas::TablePart::Rows
               ? std::pair<std::size_t, std::size_t>{cell.row, std::size_t{cell.row} + cell.rows}
               : std::pair<std::size_t, std::size_t>{cell.column, std::size_t{cell.column} + cell.columns};
}
// The same for the cell of the table that the paragraph is in, at any depth. Nothing if it is in none.
std::optional<std::pair<std::size_t, std::size_t>> linesOf(const Document& document, BlockId paragraph,
                                                           const Table& table, PageCanvas::TablePart part) {
    const std::optional<BlockPath> path = findNode(document, paragraph);
    for (std::size_t i = 2; path && i < path->levels.size(); ++i) {
        const auto* around = std::get_if<Ref<Table>>(&path->levels[i].node);
        if (!around || (*around)->id != table.id)
            continue;
        const std::size_t row = path->levels[i - 1].index, cell = path->levels[i - 2].index;
        if (part == PageCanvas::TablePart::Rows)
            return mergedRows((*around)->rows, row, cell);
        const Place place = placesOf(*(*around)->rows[row])[cell];
        return std::pair{static_cast<std::size_t>(place.column), static_cast<std::size_t>(place.end())};
    }
    return {};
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

bool PageCanvas::selectBesidePointer(QPointF at, bool isExtending) {
    const std::optional<CellBeside> found = cellBesidePointer(at);
    if (!found)
        return false;
    const Ref<Table> table = findTable(session_.editor().document(), found->cell.table);
    if (!table)
        return false;
    endComposition();
    BesideDrag drag{table->id, found->part, 0, 0};
    if (isExtending) {
        const std::optional<std::pair<std::size_t, std::size_t>> from = linesOf(
            session_.editor().document(), session_.editor().selection().anchor.block, *table, drag.part);
        if (!from)
            return false;
        std::tie(drag.first, drag.end) = *from;
    } else {
        std::tie(drag.first, drag.end) = linesOf(found->cell, drag.part);
    }
    beside_ = drag;
    pointer_ = at;
    if (dragBeside(at))
        return true;
    beside_.reset();
    return false;
}

bool PageCanvas::dragBeside(QPointF to) {
    const LayoutState& state = session_.layout().state();
    if (!beside_)
        return false;
    const auto [id, part, first, end] = *beside_;
    const Ref<Table> table = findTable(session_.editor().document(), id);
    if (!table)
        return false;
    const bool areRows = part == TablePart::Rows;
    // On the closest page that has the table: from one behind it, its last rows are the closest.
    const auto isOne = [this, &table](std::size_t page, const CellBox& box) {
        return box.table == table->id && !box.isRepeated && isHere(page, box.region);
    };
    const std::size_t wanted = placeAt(to).page;
    std::optional<std::size_t> found;
    for (std::size_t away = 0; !found && away < state.pages.size() + wanted; ++away)
        for (const std::size_t each :
             {wanted - away, wanted + away}) // one before the first is behind the last
            if (each < state.pages.size() &&
                std::ranges::any_of(
                    state.pages[each]->cells, [&](const CellBox& box) { return isOne(each, box); }))
                found = each;
    if (!found)
        return false;
    const std::size_t page = *found;
    const std::uint32_t inColumn = closestColumn(
        *state.pages[page], to.x(), areRows ? besideTable : 0,
        [&](const CellBox& box) { return isOne(page, box); },
        [&](const Rect& rect) { return toViewport(page, rect); });
    // The closest cell; the narrowest, if merged ones are beside it.
    const CellBox* closest = nullptr;
    std::pair<double, std::uint32_t> best;
    for (const CellBox& box : state.pages[page]->cells) {
        if (!isOne(page, box) || box.inColumn != inColumn)
            continue;
        const QRectF area = toViewport(page, box.rect);
        const double away = areRows ? std::max({area.top() - to.y(), to.y() - area.bottom(), 0.0})
                                    : std::max({area.left() - to.x(), to.x() - area.right(), 0.0});
        const std::pair<double, std::uint32_t> now{away, areRows ? box.rows : box.columns};
        if (!closest || now < best) {
            closest = &box;
            best = now;
        }
    }
    if (!closest)
        return false;
    const auto [from, behind] = linesOf(*closest, part);
    TableArea area{table, 0, table->rows.size(), 0, table->grid.size()};
    (areRows ? area.firstRow : area.firstColumn) = std::min(first, from);
    std::size_t& last = areRows ? area.endRow : area.endColumn;
    last = std::min(last, std::max(end, behind));
    std::optional<Selection> all = selectionOver(area);
    if (!all)
        return false;
    if (from < first) // so that the selection begins where the drag did, also for the next Shift
        std::swap(all->anchor, all->head);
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
    return ColumnBorder{place.page, table,         cell->inColumn,
                        index,      isRightToLeft, isLeft ? cell->rect.x : cell->rect.x + cell->rect.width};
}

std::vector<Emu> PageCanvas::columnWidths(const Table& table) {
    session_.layout().ensureLaidOut(session_.editor().selection().head);
    const Document& document = session_.editor().document();
    const std::vector<Ref<PageLayout>>& pages = session_.layout().state().pages;
    const auto has = [&table](const Ref<PageLayout>& page) {
        return std::ranges::find(page->cells, table.id, &CellBox::table) != page->cells.end();
    };
    auto page = std::ranges::find_if(pages, has);
    if (caretRect_ && caretRect_->page < pages.size() && has(pages[caretRect_->page]))
        page = pages.begin() + static_cast<std::ptrdiff_t>(caretRect_->page);
    if (page == pages.end())
        return ColumnWidths(table.grid).all();
    // In the column with the caret, or else in the first one.
    const std::vector<CellBox>& cells = (*page)->cells;
    auto cell = std::ranges::find(cells, table.id, &CellBox::table);
    for (auto each = cell; caretRect_ && each != cells.end(); ++each)
        if (const Rect &box = each->rect, &caret = caretRect_->rect;
            each->table == table.id && caret.x >= box.x && caret.x <= box.x + box.width && caret.y >= box.y &&
            caret.y < box.y + box.height)
            cell = each;
    return shownWidths(**page, cell->inColumn, table,
                       StyleResolver().table(document, table.props).rightToLeft.value_or(false));
}

bool PageCanvas::startPulling(QPointF at) {
    const std::optional<ColumnBorder> border = columnBorderAt(at);
    if (!border)
        return false;
    const Table& table = *border->table;
    Pulling pull;
    pull.border = *border;
    pull.from = at;
    pull.start = onPage(border->page, at).x();
    pull.widths = shownWidths(*session_.layout().state().pages[border->page], border->inColumn, table,
                              border->isRightToLeft);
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
    pointer_ = at;
    if (!pulling_->isDragged && (at - pulling_->from).manhattanLength() < QApplication::startDragDistance())
        return; // a hand that shakes
    pulling_->isDragged = true;
    const Emu moved = fromPoints(onPage(pulling_->border.page, at).x() - pulling_->start);
    pulling_->moved =
        std::clamp(pulling_->border.isRightToLeft ? -moved : moved, pulling_->least, pulling_->most);
    viewport()->update();
}

void PageCanvas::finishPulling() {
    const std::optional<Pulling> pull = std::exchange(pulling_, {});
    if (!pull)
        return;
    viewport()->update(); // without the line
    if (!pull->isDragged)
        press(pull->from, Unit::Character); // it was a click
    if (pull->moved == 0)
        return;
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
    const ColumnBorder& border = pulling_->border;
    const Emu moved = pulling_->moved;
    const QRectF page = pageRect(border.page);
    const Rect place{border.x + (border.isRightToLeft ? -moved : moved), 0, 0, 0};
    const double x = snapped(toViewport(border.page, place).left());
    painter.setPen(QPen(palette().color(QPalette::Active, QPalette::Highlight).darker(130), 1, Qt::DashLine));
    painter.drawLine(QPointF(x, page.top()), QPointF(x, page.bottom()));
}

} // namespace de
