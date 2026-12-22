#include "core/base/document_limits.h"
#include "core/commands/draft.h"
#include "core/commands/table_grid.h"
#include "core/commands/tables.h"
#include "core/commands/unknown_xml.h"
#include "core/edit/block_path.h"
#include "core/model/walk.h"
#include "core/style/resolver.h"

#include <algorithm>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>

// Inserting and deleting rows and columns. Each command builds the new table from the old one, sharing all
// rows and cells that stay as they are, and then makes at most two steps of the difference.

namespace de {

namespace {

template <class T> Ref<T> shared(T value) { return std::make_shared<const T>(std::move(value)); }

// --- The caret

// The start of the first paragraph that is not in a table inside these blocks: the same command again, from
// there, is about the same table. Every list ends with one (4.3, rule 1).
std::optional<Position> startOutsideTables(const BlockList& blocks) {
    std::optional<Position> result;
    for (const Block& block : blocks) {
        if (std::holds_alternative<Ref<Paragraph>>(block))
            result = Position{blockId(block), 0};
        else if (const auto* wrapper = std::get_if<Ref<Wrapper>>(&block))
            result = startOutsideTables((*wrapper)->children);
        else if (const auto* field = std::get_if<Ref<FieldBlock>>(&block))
            result = startOutsideTables((*field)->children);
        if (result)
            break;
    }
    return result;
}

// startOutsideTables() of the cell nearest to this place, in the nearest row with cells, of two
// the lower one. A cell that is hidden by a merge stands for the one that shows. Nothing if the table has no
// cells.
std::optional<Position> placeNear(const std::vector<Ref<Row>>& rows, std::size_t row, std::uint64_t column) {
    std::optional<std::size_t> found;
    for (std::size_t distance = 0; !found && distance <= rows.size(); ++distance) {
        if (row + distance < rows.size() && !rows[row + distance]->cells.empty())
            found = row + distance;
        else if (distance > 0 && distance <= row && row - distance < rows.size() &&
                 !rows[row - distance]->cells.empty())
            found = row - distance;
    }
    if (!found)
        return {};
    const std::vector<Place> places = placesOf(*rows[*found]);
    const auto after = std::ranges::upper_bound(places, column, {}, &Place::column);
    const auto cell = static_cast<std::size_t>(std::max<std::ptrdiff_t>(after - places.begin() - 1, 0));
    const std::size_t top =
        continues(*rows[*found]->cells[cell]) ? mergedRows(rows, *found, cell).first : *found;
    const std::vector<Place> above = placesOf(*rows[top]);
    const auto shown = std::ranges::lower_bound(above, places[cell]) - above.begin();
    return startOutsideTables(rows[top]->cells[static_cast<std::size_t>(shown)]->children);
}

// --- New rows and cells

template <class Props> Ref<Props> withoutIdentity(const Ref<Props>& old) {
    if (old->unknown == UnknownProps{})
        return old;
    Props result = *old;
    removeIdentity(result.unknown);
    return shared(std::move(result));
}

// Makes cells that look like others, but are empty, not merged, and untracked.
class CellsLike {
public:
    CellsLike(const Cell& cell, IdSource& ids) : ids_(ids) {
        CellProps props = *withoutIdentity(cell.props);
        props.verticalMerge.reset();
        cell_.props = shared(std::move(props));
        const Paragraph* last = nullptr;
        walk(cell.children,
             [&last](BlockId /*id*/, const Paragraph* paragraph) { last = paragraph ? paragraph : last; });
        if (last) {
            paragraph_.props = withoutIdentity(last->props);
            paragraph_.mark.props = withoutIdentity(last->mark.props);
        }
    }

    // For all that make() gives from now on.
    template <class Change> void change(const Change& change) {
        CellProps props = *cell_.props;
        change(props);
        cell_.props = shared(std::move(props));
    }
    void setShells(std::vector<Ref<OpaqueXml>> shells) { cell_.shells = std::move(shells); }

    Ref<Cell> make() {
        Cell result = cell_;
        result.id = ids_.next<BlockId>();
        Paragraph paragraph = paragraph_;
        paragraph.id = ids_.next<BlockId>();
        result.children = BlockList(std::vector<Block>{shared(std::move(paragraph))});
        return shared(std::move(result));
    }

private:
    IdSource& ids_;
    Cell cell_;
    Paragraph paragraph_;
};

// The content controls that both rows, or both cells, are in: what comes between them is in these too.
template <class Node> std::vector<Ref<OpaqueXml>> commonShells(const Node& a, const Node& b) {
    const auto end = std::ranges::mismatch(a.shells, b.shells).in1;
    return {a.shells.begin(), end};
}

// --- The steps

// What the rows and the table become. Without any cell left the table goes. The caret goes to the cell
// nearest to the place.
Transaction replaceTable(const EditContext& context, const TableArea& area, Table changed, UndoLabel label,
                         std::size_t row, std::size_t column) {
    const Table& old = *area.table;
    Draft draft(context.document, context.selection.head);
    const Ref<Table> now = repairTable(shared(std::move(changed)));
    if (const std::optional<Position> caret = placeNear(now->rows, row, column)) {
        if (now->grid != old.grid || now->props != old.props)
            draft.add(SetBlockAttrs{old.id, TableAttrs{now->props, now->propsChange, now->grid}});
        replaceChanged(draft, old.id, 0, old.rows, now->rows, std::equal_to<>());
        draft.moveCaret(*caret);
    } else if (const std::optional<BlockPath> path = findNode(context.document, old.id)) {
        // A paragraph ends every list of blocks, so there is one behind the table.
        const BlockList& siblings = *path->siblings();
        const std::size_t index = path->levels.front().index;
        std::optional<Position> next;
        for (auto block = std::next(siblings.begin(), static_cast<std::ptrdiff_t>(index + 1));
             !next && block != siblings.end(); ++block)
            next = startOf(*block);
        draft.add(ReplaceChildren{parentOf(*path), index, 1});
        draft.moveCaret(next.value_or(draft.caret()));
    }
    deleteLoneMarkers(draft, context.document);
    return draft.finish(label);
}

// --- Columns

// What happens to the columns of a grid.
struct ColumnChange {
    enum class Kind : std::uint8_t { InsertBefore, InsertAfter, Delete };

    Kind kind;
    std::uint64_t at, count; // the first new or deleted column, and how many there are

    // The touched column beside new ones, which decides what a row does.
    std::uint64_t like() const { return kind == Kind::InsertAfter ? at - 1 : at; }

    // How many columns a cell, or the empty columns beside the cells, cover afterwards.
    std::uint64_t spanOf(const Place& old, bool isCell) const {
        if (kind == Kind::Delete) {
            const std::uint64_t first = std::max(old.column, at);
            const std::uint64_t end = std::min(old.end(), at + count);
            return old.span - (end > first ? end - first : 0);
        }
        const bool isAcross = old.column < at && at < old.end();
        const bool isLike = old.column <= like() && like() < old.end();
        return old.span + (isAcross || (isLike && !isCell) ? count : 0);
    }
};

// Builds the rows of a table with other columns.
class RowBuilder {
public:
    RowBuilder(const ColumnChange& change, const ColumnWidths& oldWidths, const ColumnWidths& newWidths,
               IdSource& ids)
        : change_(change), old_(oldWidths), new_(newWidths), ids_(ids) {}

    // The same row if nothing in it changes, null if it loses its last cell.
    Ref<Row> rebuilt(const Ref<Row>& row) {
        plan(*row);
        const std::vector<std::optional<TableWidth>> widths =
            scaledRow(widthsOver_, old_.total(), new_.total());

        RowProps props = *row->props;
        std::vector<Ref<Cell>> cells;
        cells.reserve(pieces_.size());
        for (std::size_t i = 0; i < pieces_.size(); ++i) {
            const Piece& piece = pieces_[i];
            if (piece.kind == Piece::Kind::New)
                addNew(cells, *row, piece.cell, widths[i]);
            else if (piece.kind == Piece::Kind::Cell && piece.span > 0)
                cells.push_back(resized(row->cells[piece.cell], piece.old, piece.span, widths[i]));
            else if (piece.kind != Piece::Kind::Cell)
                resizeGap(props, piece, widths[i]);
        }
        if (cells.empty() && !row->cells.empty())
            return nullptr;
        const bool hasOldProps = props == *row->props;
        if (hasOldProps && cells == row->cells)
            return row;
        Row result = *row;
        result.cells = std::move(cells);
        if (!hasOldProps)
            result.props = shared(std::move(props));
        return shared(std::move(result));
    }

private:
    // What covers some columns of the new row, from left to right.
    struct Piece {
        enum class Kind : std::uint8_t { Before, Cell, New, After };

        Kind kind = Kind::Cell;
        std::size_t cell = 0;   // its index, or that of the one that a new cell looks like
        Place old = {};         // the columns of that cell, or the empty ones
        std::uint64_t span = 0; // now
    };

    void plan(const Row& row) {
        pieces_.clear();
        widthsOver_.clear();
        std::uint64_t column = 0; // of the new grid
        const auto add = [&](const Piece& piece, const std::optional<TableWidth>& width) {
            pieces_.push_back(piece);
            widthsOver_.push_back({width, old_.of(piece.old.column, piece.old.end()),
                                   new_.of(column, column + piece.span), piece.kind == Piece::Kind::New});
            column += piece.span;
        };
        const auto addGap = [&](Piece::Kind kind, std::uint64_t at, const std::optional<std::uint32_t>& span,
                                const std::optional<TableWidth>& width) {
            const Place old{at, span.value_or(0)};
            if (old.span > 0)
                add({kind, 0, old, change_.spanOf(old, false)}, width);
        };
        const auto addNewLike = [&](std::size_t cell, const Place& old) {
            for (std::uint64_t i = 0; i < change_.count; ++i)
                add({Piece::Kind::New, cell, old, 1}, row.cells[cell]->props->width);
        };
        addGap(Piece::Kind::Before, 0, row.props->gridBefore, row.props->widthBefore);
        const std::vector<Place> places = placesOf(row);
        for (std::size_t i = 0; i < places.size(); ++i) {
            const Place& old = places[i];
            if (change_.kind == ColumnChange::Kind::InsertBefore && old.column == change_.at)
                addNewLike(i, old);
            add({Piece::Kind::Cell, i, old, change_.spanOf(old, true)}, row.cells[i]->props->width);
            if (change_.kind == ColumnChange::Kind::InsertAfter && old.end() == change_.at)
                addNewLike(i, old);
        }
        addGap(Piece::Kind::After, places.empty() ? row.props->gridBefore.value_or(0) : places.back().end(),
               row.props->gridAfter, row.props->widthAfter);
    }

    static void resizeGap(RowProps& props, const Piece& piece, const std::optional<TableWidth>& width) {
        const bool isBefore = piece.kind == Piece::Kind::Before;
        (isBefore ? props.gridBefore : props.gridAfter) =
            piece.span > 0 ? std::optional(static_cast<std::uint32_t>(piece.span)) : std::nullopt;
        (isBefore ? props.widthBefore : props.widthAfter) = piece.span > 0 ? width : std::nullopt;
    }

    static Ref<Cell> resized(const Ref<Cell>& cell, const Place& old, std::uint64_t span,
                             const std::optional<TableWidth>& width) {
        if (span == old.span && width == cell->props->width)
            return cell;
        CellProps props = *cell->props;
        props.width = width;
        if (span != old.span)
            props.gridSpan = span > 1 ? std::optional(static_cast<std::uint32_t>(span)) : std::nullopt;
        Cell result = *cell;
        result.props = shared(std::move(props));
        return shared(std::move(result));
    }

    // A cell of one column, like the one at `like`, which it stands beside.
    void addNew(std::vector<Ref<Cell>>& cells, const Row& row, std::size_t like,
                const std::optional<TableWidth>& width) {
        if (madeLike_ != row.cells[like]) { // looking for its last paragraph once is enough
            madeLike_ = row.cells[like];
            made_ = std::make_unique<CellsLike>(*madeLike_, ids_);
            const std::size_t next = change_.kind == ColumnChange::Kind::InsertBefore ? like : like + 1;
            if (next > 0 && next < row.cells.size())
                made_->setShells(commonShells(*row.cells[next - 1], *row.cells[next]));
        }
        made_->change([&width](CellProps& props) {
            props.gridSpan.reset();
            props.width = width;
        });
        cells.push_back(made_->make());
    }

    const ColumnChange& change_;
    const ColumnWidths& old_;
    const ColumnWidths& new_;
    IdSource& ids_;
    // Of the current row, one for each other.
    std::vector<Piece> pieces_;
    std::vector<WidthOver> widthsOver_;
    Ref<Cell> madeLike_;
    std::unique_ptr<CellsLike> made_;
};

// The table with a new grid and rows that fit it.
Table withColumns(const Table& old, const ColumnChange& change, std::vector<Emu> grid,
                  const ColumnWidths& oldWidths, const ColumnWidths& newWidths, IdSource& ids) {
    Table result = old;
    result.grid = std::move(grid);
    result.rows.clear();
    result.rows.reserve(old.rows.size());
    RowBuilder builder(change, oldWidths, newWidths, ids);
    for (const Ref<Row>& row : old.rows)
        if (Ref<Row> now = builder.rebuilt(row))
            result.rows.push_back(std::move(now));
    return result;
}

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
