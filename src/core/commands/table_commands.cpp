#include "core/base/document_limits.h"
#include "core/commands/draft.h"
#include "core/commands/revisions.h"
#include "core/commands/table_edit.h"
#include "core/commands/table_grid.h"
#include "core/commands/tables.h"
#include "core/edit/block_path.h"
#include "core/style/resolver.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// Inserting and deleting rows and columns.

namespace de {

namespace {

template <class T> Ref<T> shared(T value) { return std::make_shared<const T>(std::move(value)); }

std::ptrdiff_t signedOf(std::uint64_t index) { return static_cast<std::ptrdiff_t>(index); }

// What the table becomes without tracking, or with marks on new rows or cells.
Transaction replaced(const EditContext& context, const TableArea& area, Table changed, UndoLabel label,
                     std::size_t row, std::size_t column) {
    Draft draft(context.document, context.selection.head);
    replaceTable(draft, area, std::move(changed), row, column);
    deleteLoneMarkers(draft, context.document);
    return draft.finish(label);
}

} // namespace

// --- Rows

Table withNewRows(const EditContext& context, const TableArea& area, RowSide side, std::size_t count) {
    Table changed = *area.table;
    const std::size_t at = side == RowSide::Above ? area.firstRow : area.endRow;
    const Row& like = *changed.rows[side == RowSide::Above ? at : at - 1];
    const bool isBetween = at > 0 && at < changed.rows.size();

    // The places of cells that a merge continues from above the new rows to below them. By rule 5 of SPEC 4.3
    // the row above has them too, so `like` has them, whichever it is.
    std::vector<Place> merged;
    if (isBetween) {
        const Row& next = *changed.rows[at];
        const std::vector<Place> places = placesOf(next);
        for (std::size_t i = 0; i < places.size(); ++i)
            if (continues(*next.cells[i]))
                merged.push_back(places[i]);
    }
    Revisions revisions(context);
    std::vector<CellsLike> cells;
    cells.reserve(like.cells.size());
    const std::vector<Place> places = placesOf(like);
    for (std::size_t i = 0; i < places.size(); ++i) {
        cells.emplace_back(*like.cells[i], context.ids);
        if (std::ranges::binary_search(merged, places[i]))
            cells.back().change([](CellProps& props) { props.verticalMerge = VerticalMerge::Continue; });
        if (revisions.isOn()) // the new cell is in the same inserted or deleted column
            cells.back().setMarks(like.cells[i]->marks);
    }
    Row row;
    RowProps props = *withoutIdentity(like.props);
    props.repeatAsHeader.reset();
    if (at < changed.rows.size() && changed.rows[at]->props->repeatAsHeader == true)
        props.repeatAsHeader = true; // or the header would no longer start at the top
    row.props = shared(std::move(props));
    if (isBetween)
        row.shells = commonShells(*changed.rows[at - 1], *changed.rows[at]);

    std::vector<Ref<Row>> added;
    for (; count > 0; --count) {
        row.id = context.ids.next<BlockId>();
        row.cells.clear();
        for (CellsLike& each : cells)
            row.cells.push_back(each.make());
        added.push_back(revisions.inserted(shared(row)));
    }
    changed.rows.insert(changed.rows.begin() + signedOf(at), added.begin(), added.end());
    return changed;
}

Transaction insertRows(const EditContext& context, RowSide side) {
    const std::optional<TableArea> area = touchedArea(context.document, context.selection);
    if (!area)
        return {};
    return replaced(context, *area, withNewRows(context, *area, side, area->newRows()), UndoLabel::InsertRows,
                    side == RowSide::Above ? area->firstRow : area->endRow, area->firstColumn);
}

Transaction deleteRows(const EditContext& context) {
    const std::optional<TableArea> area = touchedArea(context.document, context.selection);
    if (!area)
        return {};
    Revisions revisions(context);
    if (revisions.isOn()) {
        const std::optional<Position> next = placeBehindTable(context.document, area->table->id);
        Draft draft(context.document, context.selection.head);
        revisions.deleteRows(draft, *area);
        const std::optional<BlockPath> path = findNode(draft.document(), area->table->id);
        const auto* left = path ? std::get_if<Ref<Table>>(&path->levels.front().node) : nullptr;
        const std::optional<Position> caret =
            left ? placeNear((*left)->rows, area->firstRow, area->firstColumn) : next;
        draft.moveCaret(caret.value_or(draft.caret()));
        return draft.finish(UndoLabel::DeleteRows);
    }
    Table changed = *area->table;
    std::vector<bool> isGoing(changed.rows.size(), false);
    std::fill(isGoing.begin() + signedOf(area->firstRow), isGoing.begin() + signedOf(area->endRow), true);
    DroppedParagraphs dropped;
    changed.rows = withoutRows(changed.rows, isGoing, dropped);
    Draft draft(context.document, context.selection.head);
    replaceTable(draft, *area, std::move(changed), area->firstRow, area->firstColumn);
    moveAnchors(draft, context.document, dropped);
    deleteLoneMarkers(draft, context.document);
    return draft.finish(UndoLabel::DeleteRows);
}

// --- Columns

Result<Table> withNewColumns(const EditContext& context, const TableArea& area, bool isBefore,
                             std::size_t count) {
    const Table& table = *area.table;
    constexpr std::size_t most = DocumentLimits().tableColumns;
    if (table.grid.size() + count > most)
        return Error{ErrorCode::LimitExceeded, "table columns: at most " + std::to_string(most), "insert"};
    const ColumnChange change{isBefore ? ColumnChange::Kind::InsertBefore : ColumnChange::Kind::InsertAfter,
                              isBefore ? area.firstColumn : area.endColumn, count};

    // A new column is as wide as the one beside it, or as the mean if that has no width.
    const ColumnWidths oldWidths(table.grid);
    std::vector<Emu> widths = oldWidths.all();
    const auto usable = std::ranges::count_if(widths, [](Emu width) { return width > 0; });
    const Emu beside = widths[static_cast<std::size_t>(change.like())];
    widths.insert(widths.begin() + signedOf(change.at), count,
                  beside > 0 ? beside : oldWidths.total() / usable);
    widths = scaledTo(widths, oldWidths.total());
    const ColumnWidths newWidths = ColumnWidths::exactly(widths);
    if (!oldWidths.isUsable()) { // nothing is known about them, and nobody should think so
        widths = table.grid;
        widths.insert(widths.begin() + signedOf(change.at), count, 0);
    }
    return withColumns(table, change, std::move(widths), oldWidths, newWidths, context.ids,
                       Revisions(context).insertedMark());
}

Result<Transaction> insertColumns(const EditContext& context, ColumnSide side) {
    const std::optional<TableArea> area = touchedArea(context.document, context.selection);
    if (!area)
        return Transaction{};
    const bool isReversed = StyleResolver().table(context.document, area->table->props).rightToLeft == true;
    const bool isBefore = (side == ColumnSide::Left) != isReversed;
    Result<Table> changed = withNewColumns(context, *area, isBefore, area->newColumns());
    if (!changed)
        return changed.error();
    return replaced(context, *area, std::move(changed).value(), UndoLabel::InsertColumns, area->firstRow,
                    isBefore ? area->firstColumn : area->endColumn);
}

Transaction deleteColumns(const EditContext& context) {
    const std::optional<TableArea> area = touchedArea(context.document, context.selection);
    if (!area)
        return {};
    Revisions revisions(context);
    if (revisions.isOn()) {
        Draft draft(context.document, context.selection.head);
        revisions.deleteColumns(draft, *area, context.ids);
        return draft.finish(UndoLabel::DeleteColumns);
    }
    const Table& table = *area->table;
    Table changed = withoutColumns(table, area->firstColumn, area->endColumn, false, context.ids);
    const std::size_t row = rowsLeftBefore(table, changed, area->firstRow);
    return replaced(context, *area, std::move(changed), UndoLabel::DeleteColumns, row, area->firstColumn);
}

} // namespace de
