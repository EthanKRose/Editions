#include "core/commands/paste_cells.h"

#include "core/base/document_limits.h"
#include "core/commands/cell_selection.h"
#include "core/commands/draft.h"
#include "core/commands/revisions.h"
#include "core/commands/slice_check.h"
#include "core/commands/slice_prepare.h"
#include "core/commands/table_edit.h"
#include "core/commands/table_grid.h"
#include "core/commands/tables.h"
#include "core/edit/block_path.h"
#include "core/model/walk.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace de {

namespace {

// The only block, if it is a table.
Ref<Table> onlyTable(const BlockList& blocks) {
    const auto* table = blocks.size() == 1 ? std::get_if<Ref<Table>>(&blocks.at(0)) : nullptr;
    return table ? *table : nullptr;
}

std::size_t shownCells(const Table& table) {
    std::size_t result = 0;
    for (const Ref<Row>& row : table.rows)
        result += static_cast<std::size_t>(
            std::ranges::count_if(row->cells, [](const Ref<Cell>& cell) { return !continues(*cell); }));
    return result;
}

std::uint64_t columnsOf(const Table& table) {
    std::uint64_t result = 0;
    for (const Ref<Row>& row : table.rows)
        if (const std::vector<Place> places = placesOf(*row); !places.empty())
            result = std::max(result, places.back().end());
    return result;
}

Ref<Table> tableIn(const Document& document, BlockId id) {
    const std::optional<BlockPath> path = findNode(document, id);
    const auto* table = path ? std::get_if<Ref<Table>>(&path->levels.front().node) : nullptr;
    return table ? *table : nullptr;
}

EditContext contextFor(const EditContext& old, const Document& document) {
    return {document,  old.selection, old.tracking,    old.author,
            old.clock, old.ids,       old.typingProps, old.wallClock};
}

// Which cell takes which.
struct Pair {
    std::size_t row = 0; // of the copied cells; the other one counts from the first touched row
    std::size_t source = 0, target = 0; // indexes in their rows
};

// The pairs of cells that show, or nothing if some have no counterpart.
std::optional<std::vector<Pair>> pairsOf(const Table& source, const Table& target, std::size_t firstRow,
                                         std::uint64_t firstColumn) {
    const std::uint64_t endColumn = firstColumn + columnsOf(source);
    std::vector<Pair> result;
    for (std::size_t i = 0; i < source.rows.size(); ++i) {
        const Row &from = *source.rows[i], &to = *target.rows[firstRow + i];
        const std::vector<Place> places = placesOf(from), others = placesOf(to);
        const auto isInside = [&](const Place& place) {
            return place.column < endColumn && place.end() > firstColumn;
        };
        if (std::ranges::count_if(others, isInside) != std::ssize(places))
            return {};
        for (std::size_t j = 0; j < places.size(); ++j) {
            const Place wanted{places[j].column + firstColumn, places[j].span};
            const auto found = std::ranges::lower_bound(others, wanted);
            const auto index = static_cast<std::size_t>(found - others.begin());
            if (found == others.end() || *found != wanted ||
                continues(*to.cells[index]) != continues(*from.cells[j]))
                return {};
            if (!continues(*from.cells[j]))
                result.push_back({i, j, index});
        }
    }
    return result;
}

bool isBlank(const BlockList& blocks) {
    const auto* only = blocks.size() == 1 ? std::get_if<Ref<Paragraph>>(&blocks.at(0)) : nullptr;
    return only && (*only)->text.empty();
}

// The last one at any depth.
const Paragraph& lastOf(const BlockList& blocks) {
    const Paragraph* last = nullptr;
    walk(blocks,
         [&last](BlockId /*id*/, const Paragraph* paragraph) { last = paragraph ? paragraph : last; });
    return *last; // there is one in every cell
}
Position endOf(const BlockList& blocks) {
    const Paragraph& last = lastOf(blocks);
    return {last.id, static_cast<std::uint32_t>(last.text.size())};
}

// Only what shows of the table is pasted: the content that a merge hides goes, and the anchors in it.
Slice withoutHidden(const Slice& slice, const Table& source, DropReport& dropped) {
    std::unordered_set<BlockId> hidden;
    Table table = source;
    for (Ref<Row>& row : table.rows) {
        Row now = *row;
        for (Ref<Cell>& cell : now.cells) {
            if (!continues(*cell))
                continue;
            walk(cell->children,
                 [&hidden](BlockId id, const Paragraph* /*paragraph*/) { hidden.insert(id); });
            Cell empty = *cell;
            empty.children = emptied(cell->children);
            cell = std::make_shared<const Cell>(std::move(empty));
        }
        row = std::make_shared<const Row>(std::move(now));
    }
    Slice result = slice;
    Story body = *slice.content.stories->body();
    body.blocks = BlockList(std::vector<Block>{std::make_shared<const Table>(std::move(table))});
    const StoryId id = body.id;
    result.content.stories = std::make_shared<const StoryMap>(
        slice.content.stories->with(id, std::make_shared<const Story>(std::move(body))));
    std::vector<AnchorRecord> anchors;
    for (std::size_t i = 0; i < slice.content.anchors->size(); ++i) {
        AnchorRecord record = slice.content.anchors->at(i);
        if (hidden.contains(record.anchor.start.block) || hidden.contains(record.anchor.end.block))
            countDropped(record, dropped);
        else
            anchors.push_back(std::move(record));
    }
    result.content.anchors = std::make_shared<const AnchorTable>(std::move(anchors));
    // A field may go on into what is hidden.
    Draft part(result.content, endOf(result.content.stories->body()->blocks));
    deleteLoneMarkers(part, slice.content, true);
    result.content = part.document();
    return result;
}

// Fills cells one by one, each as a document of its own: so none costs more for the others.
class Filler {
public:
    Filler(const EditContext& context, Revisions& revisions) : context_(context), revisions_(revisions) {}

    // What is in the cell when these blocks are put behind what is there, which is only deleted text.
    // `empty` is what the cell would hold without tracking.
    BlockList filled(const BlockList& now, const BlockList& empty, const BlockList& added) {
        if (isBlank(added)) {
            moved_[blockId(added.at(0))] = endOf(now);
            return now;
        }
        Document alone;
        alone.stories = std::make_shared<const StoryMap>(
            std::vector{std::make_shared<const Story>(Story{{1}, StoryKind::Body, now, {}})});
        Draft draft(alone, endOf(now));
        std::vector<Block> blocks(added.begin(), added.end());
        const BlockId first = blockId(blocks.front());
        const Paragraph& rest = lastOf(now); // without tracking the only one
        if (revisions_.isOn()) {
            for (Block& block : blocks)
                block = revisions_.inserted(block);
            const Paragraph& like = lastOf(empty);
            if (const auto to = revisions_.insertBlocks(draft, like, blocks, true, false, context_.ids))
                moved_[first] = *to;
            if (!findParagraph(draft.document(), rest.id))
                keepId(draft, first, blockId(blocks.back()), rest.id);
            return draft.document().stories->body()->blocks;
        }
        insertBlocks(draft, blocks, context_.ids);
        const auto* last = std::get_if<Ref<Paragraph>>(&blocks.back());
        if (last) {
            draft.add(joinOf(**last, rest));
            keepId(draft, first, (*last)->id, rest.id);
        }
        return draft.document().stories->body()->blocks;
    }

    // Where a place in the added blocks is now.
    Position placeOf(const Position& place) const {
        const auto found = moved_.find(place.block);
        return found == moved_.end() ? place
                                     : Position{found->second.block, found->second.offset + place.offset};
    }

private:
    // The old paragraph has been joined to the last of the added ones. The first block takes its ID if it is
    // a paragraph, or else the last, so that the places in it stay in the cell.
    void keepId(Draft& draft, BlockId first, BlockId last, BlockId old) {
        Ref<Paragraph> paragraph = findParagraph(draft.document(), first);
        if (!paragraph)
            paragraph = findParagraph(draft.document(), last);
        const std::optional<BlockPath> path =
            paragraph ? findNode(draft.document(), paragraph->id) : std::nullopt;
        if (!path)
            return; // a step has failed, and so will the transaction
        Paragraph kept = *paragraph;
        moved_[std::exchange(kept.id, old)] = {old, 0};
        draft.add(ReplaceChildren{parentOf(*path), path->levels.front().index, 1,
                                  std::vector<Block>{std::make_shared<const Paragraph>(std::move(kept))}});
    }

    const EditContext& context_;
    Revisions& revisions_;
    std::unordered_map<BlockId, Position> moved_; // starts of paragraphs
};

// The table with the rows and columns that are missing. The area is one cell at its last row and column.
Result<Table> grown(const EditContext& context, TableArea area, std::size_t rows, std::size_t columns) {
    const std::size_t oldRows = area.table->rows.size(), oldColumns = area.table->grid.size();
    const std::size_t newRows = rows - std::min(rows, oldRows);
    const std::size_t newColumns = columns - std::min(columns, oldColumns);
    // Too many columns are refused below, by their own name.
    if (oldRows * newColumns + newRows * (oldColumns + newColumns) > maxNewTableCells &&
        columns <= DocumentLimits().tableColumns)
        return Error{ErrorCode::LimitExceeded, "the table would get too many new cells", "paste"};
    Table result = *area.table;
    if (newColumns > 0) {
        area.firstColumn = oldColumns - 1;
        area.endColumn = oldColumns;
        Result<Table> wider = withNewColumns(context, area, false, newColumns);
        if (!wider)
            return wider.error();
        result = std::move(wider).value();
    }
    if (newRows > 0) {
        area.table = std::make_shared<const Table>(std::move(result));
        area.firstRow = oldRows - 1;
        area.endRow = oldRows;
        result = withNewRows(context, area, RowSide::Below, newRows);
    }
    return result;
}

} // namespace

std::optional<Result<Transaction>> pasteCells(const EditContext& context, const Slice& slice,
                                              DropReport* dropped) {
    const Ref<Table> source = !checkSlice(slice, 0) || slice.isEmpty() // the reason comes from prepareSlice()
                                  ? nullptr
                                  : onlyTable(slice.content.stories->body()->blocks);
    if (!source || shownCells(*source) < 2)
        return {};
    std::optional<TableArea> area = touchedArea(context.document, context.selection);
    if (!area)
        return {};
    const auto refused = [] {
        return Error{ErrorCode::InvalidArgument,
                     "the copied cells and the cells here are merged in different ways", "paste"};
    };
    const std::uint64_t wanted = std::min<std::uint64_t>(columnsOf(*source), maxNewTableCells);
    Result<Table> larger = grown(context, *area, area->firstRow + source->rows.size(),
                                 area->firstColumn + static_cast<std::size_t>(wanted));
    if (!larger)
        return larger.error();
    const std::optional<std::vector<Pair>> pairs =
        pairsOf(*source, larger.value(), area->firstRow, area->firstColumn);
    if (!pairs)
        return refused();
    Draft extended(context.document, context.selection.head);
    replaceTable(extended, *area, std::move(larger).value(), area->firstRow, area->firstColumn);

    // The rest is as in pasteSlice().
    const EditContext here = contextFor(context, extended.document());
    const BlockId id = area->table->id;
    SelectedCells target{*area, {}};
    target.area.table = tableIn(here.document, id);
    target.area.endRow = area->firstRow + source->rows.size();
    target.area.endColumn = area->firstColumn + static_cast<std::size_t>(wanted);
    for (const Pair& pair : *pairs)
        target.cells.push_back(target.area.table->rows[area->firstRow + pair.row]->cells[pair.target]);
    Revisions revisions(here);
    Draft draft = withoutCells(here, target, false);
    const Ref<Table> empty = tableIn(draft.document(), id);
    Document paper = draft.document();
    const Position caret = draft.caret();
    std::optional<BlockPath> place;
    if (revisions.isOn()) {
        draft = withoutCells(here, target, true);
        place = findNode(draft.document(), draft.caret().block);
        paper.anchors = here.document.anchors;
    }
    BookmarkNames names(here.document, context.wallClock);
    DropReport hidden;
    Result<PreparedSlice> result = prepareSlice(withoutHidden(slice, *source, hidden), paper, caret, false,
                                                context.ids, names, place ? &*place : nullptr);
    if (!result)
        return result.error();
    PreparedSlice& prepared = result.value();
    const Ref<Table> added =
        prepared.blocks.size() == 1 ? onlyTable(BlockList(prepared.blocks)) : Ref<Table>();
    const bool isSame =
        added && std::ranges::equal(added->rows, source->rows, [](const auto& a, const auto& b) {
            return a->cells.size() == b->cells.size();
        });
    if (!isSame) // a slice that was not made by copySlice()
        return refused();
    for (const auto& [what, count] : hidden)
        prepared.dropped[what] += count;
    if (dropped)
        *dropped = prepared.dropped;

    for (const Step& step : prepared.definitions)
        draft.add(step);
    const Ref<Table> now = tableIn(draft.document(), id);
    std::vector<Ref<Row>> rows = now->rows;
    Filler filler(here, revisions);
    for (auto pair = pairs->begin(); pair != pairs->end();) {
        const std::size_t index = area->firstRow + pair->row;
        Row row = *rows[index];
        for (const std::size_t last = pair->row; pair != pairs->end() && pair->row == last; ++pair) {
            Cell cell = *row.cells[pair->target];
            cell.children = filler.filled(cell.children, empty->rows[index]->cells[pair->target]->children,
                                          added->rows[pair->row]->cells[pair->source]->children);
            draft.moveCaret(endOf(cell.children));
            if (cell != *row.cells[pair->target])
                row.cells[pair->target] = std::make_shared<const Cell>(std::move(cell));
        }
        if (row.cells != rows[index]->cells)
            rows[index] = std::make_shared<const Row>(std::move(row));
    }
    const Position end = draft.caret();
    replaceChanged(draft, id, 0, now->rows, rows, std::equal_to<>());
    draft.moveCaret(end);

    Transaction transaction = extended.finish(UndoLabel::Paste);
    Transaction rest = draft.finish(UndoLabel::Paste);
    transaction.steps.insert(transaction.steps.end(), std::make_move_iterator(rest.steps.begin()),
                             std::make_move_iterator(rest.steps.end()));
    transaction.selectionAfter = rest.selectionAfter;
    for (AnchorRecord& record : prepared.anchors) {
        record.anchor.start = filler.placeOf(record.anchor.start);
        record.anchor.end = filler.placeOf(record.anchor.end);
        transaction.steps.emplace_back(SetAnchor{record.anchor.id, std::move(record)});
    }
    return transaction;
}

} // namespace de
