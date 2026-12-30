#include "core/commands/table_format.h"

#include "core/commands/draft.h"
#include "core/commands/revisions.h"
#include "core/commands/table_edit.h"
#include "core/commands/table_grid.h"
#include "core/commands/tables.h"
#include "core/style/overlay.h"
#include "core/style/resolver.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace de {

namespace {

template <class T> Ref<T> shared(T value) { return std::make_shared<const T>(std::move(value)); }

// Whether a part of the cell is in the touched columns.
bool touches(const TableArea& area, const Place& cell) {
    return cell.column < area.endColumn && cell.end() > area.firstColumn;
}

// The table with these rows, as one step for the caller's label.
Transaction withRows(const EditContext& context, const Table& table, const std::vector<Ref<Row>>& rows) {
    const std::optional<ReplaceChildren> step =
        stepForChanged(table.id, 0, table.rows, rows, std::equal_to<>());
    return step ? Transaction{{*step}, context.selection, UndoLabel::TableFormat} : Transaction{};
}

} // namespace

Transaction applyTableProps(const EditContext& context, const TablePropsPatch& patch) {
    const std::optional<TableArea> area = touchedArea(context.document, context.selection);
    if (!area)
        return {};
    const Table& table = *area->table;
    TableProps now = patch.applied(*table.props);
    if (now == *table.props)
        return {};
    const Table changed = Revisions(context).formatted(table, shared(std::move(now)));
    return {{SetBlockAttrs{table.id, TableAttrs{changed.props, changed.propsChange, changed.grid}}},
            context.selection,
            UndoLabel::TableFormat};
}

Transaction applyRowProps(const EditContext& context, const RowPropsPatch& patch) {
    const std::optional<TableArea> area = touchedArea(context.document, context.selection);
    if (!area)
        return {};
    Revisions revisions(context);
    std::vector<Ref<Row>> rows = area->table->rows;
    for (std::size_t i = area->firstRow; i < area->endRow; ++i) {
        const RowProps& old = *rows[i]->props;
        RowProps now = patch.applied(old);
        now.gridBefore = old.gridBefore;
        now.gridAfter = old.gridAfter;
        now.widthBefore = old.widthBefore;
        now.widthAfter = old.widthAfter;
        if (now != old)
            rows[i] = shared(revisions.formatted(*rows[i], shared(std::move(now))));
    }
    return withRows(context, *area->table, rows);
}

Transaction applyCellProps(const EditContext& context, const CellPropsPatch& patch) {
    const std::optional<TableArea> area = touchedArea(context.document, context.selection);
    if (!area)
        return {};
    Revisions revisions(context);
    std::vector<Ref<Row>> rows = area->table->rows;
    for (std::size_t i = area->firstRow; i < area->endRow; ++i) {
        const std::vector<Place> places = placesOf(*rows[i]);
        Row row = *rows[i];
        for (std::size_t j = 0; j < places.size(); ++j) {
            if (!touches(*area, places[j]))
                continue;
            const CellProps& old = *row.cells[j]->props;
            CellProps now = patch.applied(old);
            now.gridSpan = old.gridSpan;
            now.verticalMerge = old.verticalMerge;
            now.width = old.width;
            if (now != old)
                row.cells[j] = shared(revisions.formatted(*row.cells[j], shared(std::move(now))));
        }
        if (row.cells != rows[i]->cells)
            rows[i] = shared(std::move(row));
    }
    return withRows(context, *area->table, rows);
}

Result<Transaction> setColumnWidths(const EditContext& context, const std::vector<Emu>& widths) {
    const std::optional<TableArea> area = touchedArea(context.document, context.selection);
    if (!area)
        return Transaction{};
    const Table& table = *area->table;
    if (widths.size() != table.grid.size())
        return Error{ErrorCode::InvalidArgument, "the table has another number of columns",
                     std::to_string(table.grid.size())};
    Emu left = maxSaneWidth;
    for (const Emu width : widths) {
        if (width <= 0 || width > std::min(left, widestLength))
            return Error{ErrorCode::InvalidArgument, "a column cannot be that wide", std::to_string(width)};
        left -= width;
    }
    const ColumnWidths before(table.grid);
    const ColumnWidths after = ColumnWidths::exactly(widths);
    const Table changed =
        withColumns(table, {ColumnChange::Kind::Delete, 0, 0}, widths, before, after, context.ids);
    TableProps props = *table.props;
    props.width = inProportion(props.width, before.total(), after.total());
    props.fixedLayout = true; // else its content would have the last word
    Transaction result = withRows(context, table, changed.rows);
    if (widths != table.grid || props != *table.props)
        result.steps.insert(
            result.steps.begin(),
            SetBlockAttrs{table.id, TableAttrs{props == *table.props ? table.props : shared(std::move(props)),
                                               table.propsChange, widths}});
    if (result.steps.empty())
        return Transaction{};
    result.selectionAfter = context.selection;
    result.label = UndoLabel::ColumnWidths;
    return result;
}

std::vector<Emu> leastColumnWidths(const Document& document, const Table& table) {
    constexpr Emu forText = fromPoints(5); // as layout leaves at least
    std::vector<Emu> result(table.grid.size(), forText);
    StyleResolver resolver;
    for (std::size_t i = 0; i < table.rows.size(); ++i) {
        const Row& row = *table.rows[i];
        TablePlace place{table.props, static_cast<std::uint32_t>(i),
                         static_cast<std::uint32_t>(table.rows.size()), 0,
                         static_cast<std::uint32_t>(row.cells.size())};
        const std::vector<Place> places = placesOf(row);
        for (; place.column < place.columns; ++place.column) {
            const Place& at = places[place.column];
            if (at.span != 1 || at.column >= result.size())
                continue;
            const CellProps cell = resolver.cell(document, row.cells[place.column]->props, place);
            const auto padding = [](const std::optional<Emu>& side) {
                return std::clamp<Emu>(side.value_or(0), 0, fromPoints(1584)); // no page is wider
            };
            Emu& least = result[static_cast<std::size_t>(at.column)];
            least = std::max(least, padding(cell.marginStart) + padding(cell.marginEnd) + forText);
        }
    }
    return result;
}

std::optional<TableAreaLook> tableLookOf(const EditContext& context) {
    const std::optional<TableArea> area = touchedArea(context.document, context.selection);
    if (!area)
        return {};
    const Document& document = context.document;
    const Table& table = *area->table;
    StyleResolver resolver;
    TableAreaLook result{resolver.table(document, table.props), {}, {}, table.grid};
    std::optional<CellProps> cells;
    for (std::size_t i = area->firstRow; i < area->endRow; ++i) {
        const Row& row = *table.rows[i];
        TablePlace place{table.props, static_cast<std::uint32_t>(i),
                         static_cast<std::uint32_t>(table.rows.size()), 0,
                         static_cast<std::uint32_t>(row.cells.size())};
        const RowProps look = resolver.row(document, row.props, place);
        if (i == area->firstRow)
            result.row = look;
        else
            keepCommon(result.row, look);
        const std::vector<Place> places = placesOf(row);
        for (; place.column < place.columns; ++place.column) {
            if (!touches(*area, places[place.column]))
                continue;
            const CellProps cell = resolver.cell(document, row.cells[place.column]->props, place);
            if (cells)
                keepCommon(*cells, cell);
            else
                cells = cell;
        }
    }
    result.cell = cells.value_or(CellProps());
    return result;
}

} // namespace de
