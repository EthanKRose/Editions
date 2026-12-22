#include "core/base/document_limits.h"
#include "core/commands/table_edit.h"
#include "core/commands/table_grid.h"
#include "core/commands/tables.h"
#include "core/style/resolver.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>

// Inserting and deleting rows and columns.

namespace de {

namespace {

template <class T> Ref<T> shared(T value) { return std::make_shared<const T>(std::move(value)); }

std::ptrdiff_t signedOf(std::uint64_t index) { return static_cast<std::ptrdiff_t>(index); }

} // namespace

// --- Rows

Transaction insertRows(const EditContext& context, RowSide side) {
    const std::optional<TableArea> area = touchedArea(context.document, context.selection);
    if (!area)
        return {};
    Table changed = *area->table;
    const std::size_t at = side == RowSide::Above ? area->firstRow : area->endRow;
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
    std::vector<CellsLike> cells;
    cells.reserve(like.cells.size());
    const std::vector<Place> places = placesOf(like);
    for (std::size_t i = 0; i < places.size(); ++i) {
        cells.emplace_back(*like.cells[i], context.ids);
        if (std::ranges::binary_search(merged, places[i]))
            cells.back().change([](CellProps& props) { props.verticalMerge = VerticalMerge::Continue; });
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
    for (std::size_t count = area->newRows(); count > 0; --count) {
        row.id = context.ids.next<BlockId>();
        row.cells.clear();
        for (CellsLike& each : cells)
            row.cells.push_back(each.make());
        added.push_back(shared(row));
    }
    changed.rows.insert(changed.rows.begin() + signedOf(at), added.begin(), added.end());
    return replaceTable(context, *area, std::move(changed), UndoLabel::InsertRows, at, area->firstColumn);
}

Transaction deleteRows(const EditContext& context) {
    const std::optional<TableArea> area = touchedArea(context.document, context.selection);
    if (!area)
        return {};
    Table changed = *area->table;
    std::vector<bool> isGoing(changed.rows.size(), false);
    std::fill(isGoing.begin() + signedOf(area->firstRow), isGoing.begin() + signedOf(area->endRow), true);
    changed.rows = withoutRows(changed.rows, isGoing);
    return replaceTable(context, *area, std::move(changed), UndoLabel::DeleteRows, area->firstRow,
                        area->firstColumn);
}

// --- Columns

Result<Transaction> insertColumns(const EditContext& context, ColumnSide side) {
    const std::optional<TableArea> area = touchedArea(context.document, context.selection);
    if (!area)
        return Transaction{};
    const Table& table = *area->table;
    const std::size_t count = area->newColumns();
    constexpr std::size_t most = DocumentLimits().tableColumns;
    if (table.grid.size() + count > most)
        return Error{ErrorCode::LimitExceeded, "table columns: at most " + std::to_string(most), "insert"};
    const bool isReversed = StyleResolver().table(context.document, table.props).rightToLeft == true;
    const bool isBefore = (side == ColumnSide::Left) != isReversed;
    const ColumnChange change{isBefore ? ColumnChange::Kind::InsertBefore : ColumnChange::Kind::InsertAfter,
                              isBefore ? area->firstColumn : area->endColumn, count};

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
    return replaceTable(context, *area,
                        withColumns(table, change, std::move(widths), oldWidths, newWidths, context.ids),
                        UndoLabel::InsertColumns, area->firstRow, static_cast<std::size_t>(change.at));
}

Transaction deleteColumns(const EditContext& context) {
    const std::optional<TableArea> area = touchedArea(context.document, context.selection);
    if (!area)
        return {};
    const Table& table = *area->table;
    const ColumnChange change{ColumnChange::Kind::Delete, area->firstColumn,
                              area->endColumn - area->firstColumn};
    const auto without = [&area](std::vector<Emu> widths) {
        widths.erase(widths.begin() + signedOf(area->firstColumn),
                     widths.begin() + signedOf(area->endColumn));
        return widths;
    };
    const ColumnWidths oldWidths(table.grid);
    const ColumnWidths newWidths = ColumnWidths::exactly(without(oldWidths.all()));
    Table changed = withColumns(table, change, without(table.grid), oldWidths, newWidths, context.ids);
    std::size_t row = 0; // the first touched one, or the next if that goes, among those that stay
    for (std::size_t i = 0; i < area->firstRow; ++i)
        if (row < changed.rows.size() && changed.rows[row]->id == table.rows[i]->id)
            ++row;
    TableProps props = *table.props;
    // As wide as its columns, or a share of what is around it: neither is a share of the table itself.
    props.width = inProportion(props.width, oldWidths.total(), newWidths.total());
    if (props != *table.props)
        changed.props = shared(std::move(props));
    return replaceTable(context, *area, std::move(changed), UndoLabel::DeleteColumns, row, area->firstColumn);
}

} // namespace de
