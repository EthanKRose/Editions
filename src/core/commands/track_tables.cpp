#include "core/commands/track_deletion.h"
#include "core/edit/block_path.h"
#include "core/model/walk.h"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

// The part of a deletion that is in tables. Each step on something in a table copies its row list, so all
// that can be done in one step for the whole table is done here: marks, text and rows that go for real, and
// joins of paragraphs.

namespace de {

namespace {

bool isDeleted(const Ref<RevisionMarks>& marks) { return marks && marks->deleted; }

template <class Node> bool holdsAny(const Node& node, const std::set<BlockId>& paragraphs) {
    bool result = false;
    walk(node, [&](BlockId id, const Paragraph* paragraph) {
        result = result || (paragraph && paragraphs.contains(id));
    });
    return result;
}

// The paragraphs in the list, also in containers but not in tables.
void addParagraphs(const BlockList& blocks, std::vector<Ref<Paragraph>>& result) {
    for (const Block& block : blocks)
        std::visit(
            [&result](const auto& node) {
                using Node = std::remove_cvref_t<decltype(*node)>;
                if constexpr (std::is_same_v<Node, Paragraph>)
                    result.push_back(node);
                else if constexpr (holdsBlocks<Node>)
                    addParagraphs(node->children, result);
            },
            block);
}

} // namespace

// The nodes are the very same if nothing in them changes.
Ref<Paragraph> Revisions::marked(const Ref<Paragraph>& paragraph, Tables& tables, bool isWaiting) {
    const auto found = tables.parts.find(paragraph->id);
    if (found == tables.parts.end())
        return paragraph;
    const Part& part = *found->second;
    const std::vector<Segment> segments = segmentsOf(*paragraph, part.from, part.to);
    if (std::ranges::any_of(segments, &Segment::isReal) && tables.held.contains(paragraph->id))
        return paragraph;
    tables.done.insert(paragraph->id);
    const bool isEndDone = part.isEndGoing && !isWaiting && !isMine(paragraph->mark.marks);
    if (isEndDone)
        tables.ended.insert(paragraph->id);
    const bool isEndMarked = isEndDone && !isDeleted(paragraph->mark.marks);
    const bool isTextChanged = std::ranges::any_of(
        segments, [](const Segment& segment) { return segment.isReal || segment.isChanged; });
    if (!isTextChanged && !isEndMarked)
        return paragraph;
    Paragraph result = isTextChanged ? *deletedIn(*paragraph, part.from, part.to) : *paragraph;
    if (isEndMarked)
        result.mark.marks = deletedMarks(result.mark.marks);
    return std::make_shared<const Paragraph>(std::move(result));
}

Ref<OpaqueBlock> Revisions::marked(const Ref<OpaqueBlock>& block, Tables& /*tables*/, bool /*isWaiting*/) {
    return block;
}

// Without any row if all are mine and go.
Ref<Table> Revisions::marked(const Ref<Table>& table, Tables& tables, bool /*isWaiting*/) {
    const auto found = tables.rows.find(table->id);
    const Rows going = found == tables.rows.end() ? Rows{} : found->second;
    std::vector<Ref<Row>> rows = table->rows;
    std::vector<bool> isGoing(rows.size(), false);
    bool isLosing = false;
    bool isHeld = false;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const bool isCovered = i >= going.first && i < going.end;
        if (isCovered && isMine(rows[i]->marks)) {
            isGoing[i] = true;
            isLosing = true;
            isHeld = isHeld || holdsAny(rows[i], tables.held);
            continue;
        }
        Row row = *rows[i];
        for (Ref<Cell>& cell : row.cells)
            cell = joined(marked(cell, tables, false), tables);
        if (isCovered && !isDeleted(row.marks))
            row.marks = deletedMarks(row.marks);
        if (row.cells != rows[i]->cells || row.marks != rows[i]->marks)
            rows[i] = std::make_shared<const Row>(std::move(row));
    }
    if (isHeld)
        tables.losing.insert(table->id);
    else if (isLosing)
        rows = withoutRows(rows, isGoing);
    if (rows == table->rows)
        return table;
    Table result = *table;
    result.rows = std::move(rows);
    return std::make_shared<const Table>(std::move(result));
}

// Of a cell or container.
template <class Node> Ref<Node> Revisions::marked(const Ref<Node>& node, Tables& tables, bool /*isWaiting*/) {
    const bool isWaiting = node->id == tables.waiting;
    bool isChanged = false;
    std::vector<Block> children;
    for (const Block& block : node->children) {
        Block now = std::visit(
            [&](const auto& child) { return Block(this->marked(child, tables, isWaiting)); }, block);
        const bool isSame = sameNode(now, block);
        isChanged = isChanged || !isSame;
        const auto* table = isSame ? nullptr : std::get_if<Ref<Table>>(&now);
        if (!table || !(*table)->rows.empty())
            children.push_back(std::move(now));
        else if (node->children.size() == 1) // as replaceRows()
            children.emplace_back(emptyWith((*table)->id));
    }
    if (!isChanged)
        return node;
    Node result = *node;
    result.children = BlockList(children);
    return std::make_shared<const Node>(std::move(result));
}

// Takes my paragraph ends out that go, by the same steps as elsewhere, but on a document with only this cell.
Ref<Cell> Revisions::joined(const Ref<Cell>& cell, Tables& tables) {
    std::vector<Ref<Paragraph>> own;
    addParagraphs(cell->children, own);
    std::erase_if(own, [&](const Ref<Paragraph>& paragraph) {
        const auto part = tables.parts.find(paragraph->id);
        return part == tables.parts.end() || !part->second->isEndGoing || !isMine(paragraph->mark.marks);
    });
    if (own.empty() || holdsAny(cell, tables.held))
        return cell;
    Document alone;
    alone.stories = std::make_shared<const StoryMap>(std::vector<Ref<Story>>{
        std::make_shared<const Story>(Story{{1}, StoryKind::Body, cell->children, {}})});
    Draft draft(alone, {own.front()->id, 0});
    for (const Ref<Paragraph>& paragraph : own | std::views::reverse) {
        tables.ended.insert(paragraph->id);
        deleteMark(draft, paragraph->id);
    }
    Cell result = *cell;
    result.children = draft.document().stories->body()->blocks;
    return std::make_shared<const Cell>(std::move(result));
}

void Revisions::markTables(Draft& draft, const Deletion& deletion, Tables& tables) {
    for (const Part& part : deletion.parts)
        tables.parts.emplace(part.paragraph->id, &part);
    tables.held.merge(blocksWithPlaces(draft));
    for (const Ref<Table>& table : deletion.tables) {
        const Ref<Table> now = marked(table, tables, false);
        if (now->rows.empty() && !table->rows.empty())
            replaceRows(draft, table->id, {});
        else
            replaceChanged(draft, table->id, 0, table->rows, now->rows, std::equal_to<>());
    }
    for (const BlockId id : tables.losing) {
        const std::optional<BlockPath> path = findNode(draft.document(), id);
        if (!path)
            continue;
        const std::vector<Ref<Row>> rows = std::get<Ref<Table>>(path->levels.front().node)->rows;
        const Rows& going = deletion.rows.at(id);
        std::vector<bool> isGoing(rows.size(), false);
        for (std::size_t i = going.first; i < going.end; ++i)
            isGoing[i] = isMine(rows[i]->marks);
        replaceRows(draft, id, withoutRows(rows, isGoing));
    }
}

} // namespace de
