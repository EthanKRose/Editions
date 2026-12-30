#include "core/base/document_limits.h"
#include "core/commands/draft.h"
#include "core/commands/table_edit.h"
#include "core/commands/table_grid.h"
#include "core/commands/tables.h"
#include "core/edit/block_path.h"
#include "core/model/walk.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

// Merging and splitting cells.

namespace de {

namespace {

constexpr const char* mergeAction = "merge cells";
constexpr const char* splitAction = "split a cell";

template <class T> Ref<T> shared(T value) { return std::make_shared<const T>(std::move(value)); }

std::optional<std::uint32_t> spanOf(std::uint64_t columns) {
    return columns > 1 ? std::optional(static_cast<std::uint32_t>(columns)) : std::nullopt;
}
std::optional<std::uint32_t> gapOf(std::uint64_t columns) {
    return columns > 0 ? std::optional(static_cast<std::uint32_t>(columns)) : std::nullopt;
}

// --- Merging

// The cells of a row that reach into the columns of the area, from the first up to the end.
std::pair<std::size_t, std::size_t> cellsIn(const TableArea& area, const std::vector<Place>& places) {
    const auto first = std::ranges::upper_bound(places, area.firstColumn, {}, &Place::end);
    const auto end = std::ranges::lower_bound(places, area.endColumn, {}, &Place::column);
    return {static_cast<std::size_t>(first - places.begin()),
            static_cast<std::size_t>(std::max(first, end) - places.begin())};
}

// Makes the area as large as it must be to cut no cell and no merge.
void widen(TableArea& area) {
    const std::vector<Ref<Row>>& rows = area.table->rows;
    for (bool isGrowing = true; isGrowing;) {
        const std::size_t firstRow = area.firstRow, endRow = area.endRow;
        const std::size_t firstColumn = area.firstColumn, endColumn = area.endColumn;
        for (std::size_t row = firstRow; row < endRow; ++row) {
            const std::vector<Place> places = placesOf(*rows[row]);
            const auto [first, end] = cellsIn(area, places);
            if (first == end)
                continue;
            area.firstColumn = std::min(area.firstColumn, static_cast<std::size_t>(places[first].column));
            area.endColumn = std::max(area.endColumn, static_cast<std::size_t>(places[end - 1].end()));
            if (row != firstRow && row + 1 != endRow)
                continue; // a merge that reaches out of the area is in one of these rows
            for (std::size_t cell = first; cell < end; ++cell) {
                const auto [top, bottom] = mergedRows(rows, row, cell);
                area.firstRow = std::min(area.firstRow, top);
                area.endRow = std::max(area.endRow, bottom);
            }
        }
        isGrowing = area.firstRow != firstRow || area.endRow != endRow || area.firstColumn != firstColumn ||
                    area.endColumn != endColumn;
    }
}

struct Ends {
    Position start, end;
};
// Of the text of a cell, which has a paragraph.
Ends endsOf(const BlockList& blocks) {
    std::optional<Ends> result;
    walk(blocks, [&result](BlockId id, const Paragraph* paragraph) {
        if (!paragraph)
            return;
        const Position last{id, static_cast<std::uint32_t>(paragraph->text.size())};
        result = Ends{result ? result->start : Position{id, 0}, last};
    });
    return result.value_or(Ends{});
}

// Whether the cell will go when all insertions are rejected, or all deletions accepted.
struct Fate {
    bool isInserted = false, isDeleted = false;
};
Fate fateOf(const Row& row, const Cell& cell) {
    Fate result;
    for (const Ref<RevisionMarks>& marks : {row.marks, cell.marks}) {
        result.isInserted = result.isInserted || (marks && marks->inserted);
        result.isDeleted = result.isDeleted || (marks && marks->deleted);
    }
    return result;
}

// Whether a field has some of its markers in these blocks, and others elsewhere in the story.
bool cutsField(const Document& document, BlockId table, const BlockList& blocks) {
    const auto pairsIn = [](const BlockList& list) {
        PairCounts result;
        walk(list, [&result](BlockId /*id*/, const Paragraph* paragraph) {
            if (paragraph)
                countPairs(paragraph->objects, result);
        });
        return result;
    };
    const PairCounts here = pairsIn(blocks);
    if (here.empty())
        return false;
    const std::optional<BlockPath> path = findNode(document, table);
    if (!path)
        return false;
    const PairCounts all = pairsIn(path->story->blocks);
    return std::ranges::any_of(here, [&all](const auto& pair) { return all.at(pair.first) != pair.second; });
}

// The row with one cell, the one at `first`, in the place of those up to `end`, which there are.
Row withOneCell(const Row& row, const TableArea& area, const ColumnWidths& widths, std::size_t first,
                std::size_t end) {
    const std::vector<Place> places = placesOf(row);
    const auto widthOver = [&widths](const std::optional<TableWidth>& width, const Place& old,
                                     const Place& now) {
        return inProportion(width, widths.of(old.column, old.end()), widths.of(now.column, now.end()));
    };
    const Place now{area.firstColumn, area.endColumn - area.firstColumn};
    Cell cell = *row.cells[first];
    CellProps look = *cell.props;
    look.gridSpan = spanOf(now.span);
    look.width = widthOver(look.width, places[first], now);
    look.borderEnd = row.cells[end - 1]->props->borderEnd;
    cell.props = shared(std::move(look));

    Row result = row;
    RowProps props = *row.props;
    if (first == 0 && places.front().column > now.column) { // some of what was empty is part of the cell
        props.gridBefore = gapOf(now.column);
        props.widthBefore = now.column > 0
                                ? widthOver(props.widthBefore, {0, places.front().column}, {0, now.column})
                                : std::nullopt;
    }
    const std::uint64_t rowEnd = places.back().end();
    if (const std::uint64_t gap = props.gridAfter.value_or(0); end == places.size() && gap > 0) {
        const std::uint64_t taken = std::min(now.end() - std::min(now.end(), rowEnd), gap);
        props.gridAfter = gapOf(gap - taken);
        props.widthAfter = gap > taken
                               ? widthOver(props.widthAfter, {rowEnd, gap}, {rowEnd + taken, gap - taken})
                               : std::nullopt;
    }
    if (props != *row.props)
        result.props = shared(std::move(props));
    const auto at = result.cells.begin();
    result.cells.erase(at + static_cast<std::ptrdiff_t>(first) + 1, at + static_cast<std::ptrdiff_t>(end));
    result.cells[first] = shared(std::move(cell));
    return result;
}

template <class Change> void changeCell(Row& row, std::size_t index, const Change& change) {
    Cell cell = *row.cells[index];
    CellProps props = *cell.props;
    change(cell, props);
    if (props != *cell.props)
        cell.props = shared(std::move(props));
    row.cells[index] = shared(std::move(cell));
}

} // namespace

Result<Transaction> mergeCells(const EditContext& context) {
    const auto refusal = [](const char* message) {
        return Error{ErrorCode::InvalidArgument, message, mergeAction};
    };
    std::optional<TableArea> area = touchedArea(context.document, context.selection);
    if (!area || area->isOneCell)
        return refusal("select several cells of a table to merge them");
    widen(*area);

    Table changed = *area->table;
    const ColumnWidths widths(changed.grid);
    std::vector<Block> content;
    Ref<Cell> top; // the one that shows afterwards
    Fate fate;
    // Paragraphs of cells without text, for which no place is known yet; and those that go, each with the
    // place next to it in what is left, which is at the end of that if nothing comes after it.
    std::vector<BlockId> waiting;
    std::unordered_map<BlockId, Position> dropped;
    Position last;
    for (std::size_t i = area->firstRow; i < area->endRow; ++i) {
        const Row& row = *changed.rows[i];
        const auto [first, end] = cellsIn(*area, placesOf(row));
        if (first == end)
            return refusal("a row has no cell there, so that these cells cannot be one");
        if (!top) {
            top = row.cells[first];
            fate = fateOf(row, *top);
            last = endsOf(top->children).end;
        }
        for (std::size_t cell = first; cell < end; ++cell) {
            const Cell& each = *row.cells[cell];
            if (hasNoText(each)) {
                walk(each.children,
                     [&waiting](BlockId id, const Paragraph* /*paragraph*/) { waiting.push_back(id); });
                continue;
            }
            const auto [isInserted, isDeleted] = fateOf(row, each);
            if ((fate.isInserted && !isInserted) || (fate.isDeleted && !isDeleted))
                return refusal(
                    "the first of these cells is inserted or deleted, and others are not: accept or "
                    "reject that first");
            content.insert(content.end(), each.children.begin(), each.children.end());
            const Ends ends = endsOf(each.children);
            for (const BlockId id : std::exchange(waiting, {}))
                dropped.emplace(id, ends.start);
            last = ends.end;
        }
    }
    if (content.empty()) // the paragraphs of the first cell stay
        waiting.erase(waiting.begin(), waiting.begin() + static_cast<std::ptrdiff_t>(top->children.size()));
    for (const BlockId id : waiting)
        dropped.emplace(id, last);
    const BlockList children = content.empty() ? top->children : BlockList(std::move(content));
    if (cutsField(context.document, changed.id, children))
        return refusal("a field goes on from one of these cells to another place, and would be cut");

    const bool isTall = area->endRow - area->firstRow > 1;
    for (std::size_t i = area->firstRow; i < area->endRow; ++i) {
        const auto [first, end] = cellsIn(*area, placesOf(*changed.rows[i]));
        Row row = withOneCell(*changed.rows[i], *area, widths, first, end);
        const bool isFirst = i == area->firstRow;
        changeCell(row, first, [&](Cell& cell, CellProps& props) {
            props.verticalMerge = !isTall   ? std::nullopt
                                  : isFirst ? std::optional(VerticalMerge::Start)
                                            : std::optional(VerticalMerge::Continue);
            cell.marks = top->marks;
            if (isFirst)
                cell.children = children;
            else
                cell.children = CellsLike(cell, context.ids).make()->children;
        });
        changed.rows[i] = shared(std::move(row));
    }
    Draft draft(context.document, context.selection.head);
    replaceTable(draft, *area, std::move(changed), area->firstRow, area->firstColumn);
    moveAnchors(draft, context.document, dropped);
    return draft.finish(UndoLabel::MergeCells);
}

// --- Splitting

namespace {

// Where the new cells end in the grid, which gets the edges that it lacks.
struct NewGrid {
    std::vector<Emu> widths;
    std::vector<std::uint64_t> edges; // of the old edges, the new numbers; one more than old columns
    std::vector<Place> parts;         // of the cell

    Place placeOf(const Place& old) const {
        const std::uint64_t first = edges[static_cast<std::size_t>(old.column)];
        return {first, edges[static_cast<std::size_t>(old.end())] - first};
    }
};

NewGrid gridFor(const ColumnWidths& old, const Place& cell, std::size_t columns) {
    const auto at = [&old](std::uint64_t edge) { return old.of(0, edge); };
    std::vector<Emu> wanted; // where the parts end, but for the last one
    if (cell.span == columns) {
        for (std::uint64_t edge = cell.column + 1; edge < cell.end(); ++edge)
            wanted.push_back(at(edge));
    } else {
        const Emu total = old.of(cell.column, cell.end());
        const Emu tolerance = std::min(emuPerPoint, total / static_cast<Emu>(columns) / 4);
        Emu place = at(cell.column);
        for (const Emu width : equalParts(total, columns)) {
            place += width;
            wanted.push_back(place);
            for (std::uint64_t edge = cell.column + 1; edge < cell.end(); ++edge)
                if (at(edge) >= place - tolerance && at(edge) <= place + tolerance)
                    wanted.back() = at(edge);
        }
        wanted.pop_back();
    }

    NewGrid result;
    std::uint64_t partStart = 0;
    Emu last = 0;
    std::size_t next = 0;
    const auto addColumn = [&](Emu end) {
        result.widths.push_back(end - last);
        last = end;
    };
    const auto endPart = [&] {
        result.parts.push_back({partStart, result.widths.size() - partStart});
        partStart = result.widths.size();
    };
    result.edges.push_back(0);
    for (std::uint64_t column = 0; column < old.size(); ++column) {
        const bool isInCell = cell.column <= column && column < cell.end();
        if (column == cell.column)
            partStart = result.widths.size();
        for (; isInCell && next < wanted.size() && wanted[next] < at(column + 1); ++next) {
            addColumn(wanted[next]);
            endPart();
        }
        addColumn(at(column + 1));
        result.edges.push_back(result.widths.size());
        const bool isWanted = isInCell && next < wanted.size() && wanted[next] == at(column + 1);
        next += isWanted ? 1 : 0;
        if (isWanted || column + 1 == cell.end())
            endPart();
    }
    return result;
}

// The rows of a table while one of its cells is split.
class Splitter {
public:
    Splitter(const NewGrid& grid, const ColumnWidths& oldWidths, const Place& cell, const Cell& top,
             IdSource& ids)
        : grid_(grid), widths_(oldWidths), cell_(cell), like_(top, ids), ids_(ids) {
        like_.setMarks(top.marks);
        like_.setShells(top.shells);
    }

    // The row in the new grid, with the parts in the place of the cell if it covers this row.
    Ref<Row> inNewGrid(const Ref<Row>& row, bool hasCell) {
        const std::vector<Place> places = placesOf(*row);
        Row result = *row;
        result.cells.clear();
        for (std::size_t i = 0; i < places.size(); ++i) {
            const std::uint64_t span = grid_.placeOf(places[i]).span;
            if (hasCell && places[i] == cell_)
                addParts(result.cells, row->cells[i]);
            else if (span == places[i].span)
                result.cells.push_back(row->cells[i]);
            else
                result.cells.push_back(
                    with(row->cells[i], [span](CellProps& props) { props.gridSpan = spanOf(span); }));
        }
        RowProps props = *row->props;
        const Place before{0, props.gridBefore.value_or(0)};
        const Place after{places.empty() ? before.end() : places.back().end(), props.gridAfter.value_or(0)};
        props.gridBefore = gapOf(grid_.placeOf(before).span);
        props.gridAfter = gapOf(grid_.placeOf(after).span);
        if (props != *row->props)
            result.props = shared(std::move(props));
        return result == *row ? row : shared(std::move(result));
    }

    // Puts `count` rows in the place of the last one, which is in the new grid: each has parts of its own,
    // and the other cells go on in all of them.
    void divideLast(std::vector<Ref<Row>>& rows, std::size_t count) {
        if (count < 2)
            return;
        Row first = *rows.back();
        if (const std::optional<Emu> height = first.props->height) {
            RowProps props = *first.props;
            props.height = std::max<Emu>(*height / static_cast<Emu>(count), 1);
            first.props = shared(std::move(props));
        }
        Row next = first;
        next.props = withoutIdentity(first.props);
        next.propsChange = nullptr;
        std::vector<CellsLike> cells;
        const std::vector<Place> places = placesOf(first);
        for (std::size_t i = 0; i < places.size(); ++i) {
            const bool isPart = std::ranges::binary_search(grid_.parts, places[i]);
            CellsLike& like = cells.emplace_back(*first.cells[i], ids_);
            like.setMarks(first.cells[i]->marks);
            like.setShells(first.cells[i]->shells);
            if (isPart)
                continue;
            like.change([](CellProps& props) { props.verticalMerge = VerticalMerge::Continue; });
            if (!continues(*first.cells[i]))
                first.cells[i] = with(first.cells[i],
                                      [](CellProps& props) { props.verticalMerge = VerticalMerge::Start; });
        }
        rows.back() = shared(std::move(first));
        for (; count > 1; --count) {
            next.id = ids_.next<BlockId>();
            next.cells.clear();
            for (CellsLike& each : cells)
                next.cells.push_back(each.make());
            rows.push_back(shared(next));
        }
    }

    // Merges the parts in these rows, or none if it is one.
    void mergeParts(std::vector<Ref<Row>>& rows, std::size_t first, std::size_t end) {
        for (std::size_t i = first; i < end; ++i) {
            const std::optional<VerticalMerge> merge = end - first < 2 ? std::nullopt
                                                       : i == first ? std::optional(VerticalMerge::Start)
                                                                    : std::optional(VerticalMerge::Continue);
            Row row = *rows[i];
            const std::vector<Place> places = placesOf(row);
            for (std::size_t cell = 0; cell < places.size(); ++cell)
                if (std::ranges::binary_search(grid_.parts, places[cell]) &&
                    row.cells[cell]->props->verticalMerge != merge)
                    row.cells[cell] =
                        with(row.cells[cell], [&merge](CellProps& props) { props.verticalMerge = merge; });
            if (row != *rows[i])
                rows[i] = shared(std::move(row));
        }
    }

private:
    template <class Change> static Ref<Cell> with(const Ref<Cell>& old, const Change& change) {
        Cell result = *old;
        CellProps props = *old->props;
        change(props);
        result.props = shared(std::move(props));
        return shared(std::move(result));
    }

    void addParts(std::vector<Ref<Cell>>& cells, const Ref<Cell>& old) {
        if (grid_.parts.size() == 1 && grid_.parts.front().span == cell_.span) {
            cells.push_back(old);
            return;
        }
        const ColumnWidths now = ColumnWidths::exactly(grid_.widths);
        const Emu whole = widths_.of(cell_.column, cell_.end());
        for (const Place& part : grid_.parts) {
            const auto resize = [&](CellProps& props) {
                props.gridSpan = spanOf(part.span);
                props.width = inProportion(old->props->width, whole, now.of(part.column, part.end()));
            };
            if (part == grid_.parts.front()) {
                cells.push_back(with(old, resize));
                continue;
            }
            like_.change(resize);
            cells.push_back(like_.make());
        }
    }

    const NewGrid& grid_;
    const ColumnWidths& widths_;
    const Place cell_;
    CellsLike like_;
    IdSource& ids_;
};

} // namespace

Result<Transaction> splitCell(const EditContext& context, std::size_t rows, std::size_t columns) {
    const auto exceeds = [](const char* what, std::size_t most) {
        return Error{ErrorCode::LimitExceeded, std::string(what) + ": at most " + std::to_string(most),
                     splitAction};
    };
    const std::optional<TableArea> area = touchedArea(context.document, context.selection);
    if (!area || !area->isOneCell)
        return Error{ErrorCode::InvalidArgument, "put the caret into one cell of a table to split it",
                     splitAction};
    if (rows == 0 || columns == 0)
        return Error{ErrorCode::InvalidArgument, "a cell needs at least one row and one column", splitAction};
    const Table& table = *area->table;
    constexpr std::size_t mostColumns = DocumentLimits().tableColumns;
    const Place cell{area->firstColumn, area->endColumn - area->firstColumn};
    if (columns > mostColumns || table.grid.size() - cell.span + columns > mostColumns)
        return exceeds("table columns", mostColumns);

    const ColumnWidths widths(table.grid);
    if (cell.span != columns &&
        widths.of(cell.column, cell.end()) / static_cast<Emu>(columns) < emuPerPoint && columns > 1)
        return Error{ErrorCode::InvalidArgument, "the cell is too narrow for so many columns", splitAction};
    const NewGrid grid = gridFor(widths, cell, columns);
    if (grid.widths.size() > mostColumns)
        return exceeds("table columns", mostColumns);
    std::size_t widest = 0; // the row with the most cells
    for (std::size_t i = area->firstRow; i < area->endRow; ++i)
        widest = std::max(widest, table.rows[i]->cells.size() - 1 + columns);
    if (rows > maxNewTableCells / widest)
        return exceeds("new cells", maxNewTableCells);

    const std::size_t covered = area->endRow - area->firstRow;
    const std::vector<Place> topPlaces = placesOf(*table.rows[area->firstRow]);
    const auto topCell = std::ranges::lower_bound(topPlaces, cell) - topPlaces.begin();
    Splitter splitter(grid, widths, cell,
                      *table.rows[area->firstRow]->cells[static_cast<std::size_t>(topCell)], context.ids);
    // Into how many rows each covered one goes, or how many of them each new cell covers.
    const std::vector<Emu> shares =
        equalParts(static_cast<Emu>(std::max(rows, covered)), std::min(rows, covered));
    Table changed = table;
    changed.rows.clear();
    for (std::size_t i = 0; i < table.rows.size(); ++i) {
        const bool isCovered = area->firstRow <= i && i < area->endRow;
        changed.rows.push_back(splitter.inNewGrid(table.rows[i], isCovered));
        if (isCovered && rows > covered)
            splitter.divideLast(changed.rows, static_cast<std::size_t>(shares[i - area->firstRow]));
    }
    if (rows >= covered) {
        for (std::size_t i = 0; i < rows; ++i)
            splitter.mergeParts(changed.rows, area->firstRow + i, area->firstRow + i + 1);
    } else {
        std::size_t first = area->firstRow;
        for (const Emu share : shares) {
            splitter.mergeParts(changed.rows, first, first + static_cast<std::size_t>(share));
            first += static_cast<std::size_t>(share);
        }
    }
    if (grid.widths.size() != table.grid.size())
        changed.grid = widths.isUsable() ? grid.widths : std::vector<Emu>(grid.widths.size(), 0);
    if (changed == table)
        return Transaction{};
    Draft draft(context.document, context.selection.head);
    replaceTable(draft, *area, std::move(changed), area->firstRow, area->firstColumn);
    return draft.finish(UndoLabel::SplitCell);
}

} // namespace de
