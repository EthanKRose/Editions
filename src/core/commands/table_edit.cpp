#include "core/commands/table_edit.h"

#include "core/edit/block_path.h"
#include "core/model/walk.h"

#include <functional>
#include <iterator>
#include <variant>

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

// Builds the rows of a table with other columns.
class RowBuilder {
public:
    RowBuilder(const ColumnChange& change, const ColumnWidths& oldWidths, const ColumnWidths& newWidths,
               IdSource& ids, const Ref<RevisionMarks>& marks)
        : change_(change), old_(oldWidths), new_(newWidths), ids_(ids), marks_(marks) {}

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
            made_->setMarks(marks_);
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
    const Ref<RevisionMarks>& marks_; // of new cells
    // Of the current row, one for each other.
    std::vector<Piece> pieces_;
    std::vector<WidthOver> widthsOver_;
    Ref<Cell> madeLike_;
    std::unique_ptr<CellsLike> made_;
};

} // namespace

// --- New rows and cells

CellsLike::CellsLike(const Cell& cell, IdSource& ids) : ids_(ids) {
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

Ref<Cell> CellsLike::make() {
    Cell result = cell_;
    result.id = ids_.next<BlockId>();
    Paragraph paragraph = paragraph_;
    paragraph.id = ids_.next<BlockId>();
    result.children = BlockList(std::vector<Block>{shared(std::move(paragraph))});
    return shared(std::move(result));
}

// --- The caret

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

std::optional<Position> placeBehindTable(const Document& document, BlockId table) {
    const std::optional<BlockPath> path = findNode(document, table);
    if (!path)
        return {};
    const BlockList& siblings = *path->siblings();
    std::optional<Position> next;
    // A paragraph ends every list of blocks, so there is one behind the table.
    for (auto block =
             std::next(siblings.begin(), static_cast<std::ptrdiff_t>(path->levels.front().index + 1));
         !next && block != siblings.end(); ++block)
        next = startOf(*block);
    return next;
}

// --- The new table

Table withColumns(const Table& old, const ColumnChange& change, std::vector<Emu> grid,
                  const ColumnWidths& oldWidths, const ColumnWidths& newWidths, IdSource& ids,
                  const Ref<RevisionMarks>& marks) {
    Table result = old;
    result.grid = std::move(grid);
    result.rows.clear();
    result.rows.reserve(old.rows.size());
    RowBuilder builder(change, oldWidths, newWidths, ids, marks);
    for (const Ref<Row>& row : old.rows)
        if (Ref<Row> now = builder.rebuilt(row))
            result.rows.push_back(std::move(now));
    return result;
}

Table withoutColumns(const Table& old, std::size_t first, std::size_t end, bool keepsWidth, IdSource& ids) {
    const auto without = [&](std::vector<Emu> widths) {
        widths.erase(widths.begin() + static_cast<std::ptrdiff_t>(first),
                     widths.begin() + static_cast<std::ptrdiff_t>(end));
        return widths;
    };
    const ColumnWidths oldWidths(old.grid);
    std::vector<Emu> grid = without(old.grid);
    std::vector<Emu> widths = without(oldWidths.all());
    if (keepsWidth && std::ranges::any_of(widths, [](Emu width) { return width > 0; })) {
        widths = scaledTo(widths, oldWidths.total());
        if (oldWidths.isUsable())
            grid = widths;
    }
    const ColumnWidths newWidths = ColumnWidths::exactly(widths);
    Table result = withColumns(old, {ColumnChange::Kind::Delete, first, end - first}, std::move(grid),
                               oldWidths, newWidths, ids);
    TableProps props = *old.props;
    // As wide as its columns, or a share of what is around it: neither is a share of the table itself.
    props.width = inProportion(props.width, oldWidths.total(), newWidths.total());
    if (props != *old.props)
        result.props = shared(std::move(props));
    return result;
}

std::size_t rowsLeftBefore(const Table& old, const Table& now, std::size_t row) {
    std::size_t result = 0;
    for (std::size_t i = 0; i < row; ++i)
        if (result < now.rows.size() && now.rows[result]->id == old.rows[i]->id)
            ++result;
    return result;
}

void replaceTable(Draft& draft, const TableArea& area, Table changed, std::size_t row, std::size_t column) {
    const Table& old = *area.table;
    const Ref<Table> now = repairTable(shared(std::move(changed)));
    if (const std::optional<Position> caret = placeNear(now->rows, row, column)) {
        if (now->grid != old.grid || now->props != old.props)
            draft.add(SetBlockAttrs{old.id, TableAttrs{now->props, now->propsChange, now->grid}});
        replaceChanged(draft, old.id, 0, old.rows, now->rows, std::equal_to<>());
        draft.moveCaret(*caret);
    } else if (const std::optional<BlockPath> path = findNode(draft.document(), old.id)) {
        const std::optional<Position> next = placeBehindTable(draft.document(), old.id);
        draft.add(ReplaceChildren{parentOf(*path), path->levels.front().index, 1});
        draft.moveCaret(next.value_or(draft.caret()));
    }
}

} // namespace de
