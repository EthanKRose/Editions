#include "core/commands/accept_changes.h"

#include "core/commands/draft.h"
#include "core/commands/tables.h"
#include "core/edit/block_path.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <ranges>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

// All functions here recurse with the nesting of blocks and fields, which importers and commands cap
// (SPEC 5.5, 8.6).

namespace de {

namespace {

bool isDeleted(const Ref<RevisionMarks>& marks) { return marks && marks->deleted; }

// --- What is tracked

bool isTracked(const InlineSlice& content);

bool isTracked(const std::vector<Run>& runs, const std::vector<InlineObject>& objects) {
    return std::ranges::any_of(runs, [](const Run& run) { return run.marks != nullptr; }) ||
           std::ranges::any_of(objects, [](const InlineObject& object) {
               const auto* field = std::get_if<Ref<Field>>(&object);
               return field && isTracked((*field)->cached);
           });
}
bool isTracked(const InlineSlice& content) { return isTracked(content.runs, content.objects); }

bool isTracked(const Paragraph& paragraph) {
    const ParagraphMark& mark = paragraph.mark;
    return paragraph.propsChange || mark.marks || (mark.sectionBreak && mark.sectionBreak->propsChange) ||
           isTracked(paragraph.runs, paragraph.objects);
}

// What is tracked in some blocks, in reading order.
struct Tracked {
    std::vector<Ref<Paragraph>> paragraphs;
    std::vector<BlockId> tables; // that lose a row or cell
    bool isAny = false;

    void add(const BlockList& blocks) {
        for (const Block& block : blocks)
            std::visit([this](const auto& node) { add(node); }, block);
    }

private:
    void add(const Ref<Paragraph>& paragraph) {
        if (isTracked(*paragraph)) {
            paragraphs.push_back(paragraph);
            isAny = true;
        }
    }
    void add(const Ref<Table>& table) {
        const std::size_t place = tables.size();
        bool isLosing = false;
        isAny = isAny || table->propsChange;
        for (const Ref<Row>& row : table->rows) {
            isAny = isAny || row->propsChange || row->marks;
            isLosing = isLosing || isDeleted(row->marks);
            for (const Ref<Cell>& cell : row->cells) {
                isAny = isAny || cell->propsChange || cell->marks;
                isLosing = isLosing || isDeleted(cell->marks);
                add(cell->children);
            }
        }
        if (isLosing)
            tables.insert(tables.begin() + static_cast<std::ptrdiff_t>(place), table->id);
    }
    void add(const Ref<Wrapper>& wrapper) { add(wrapper->children); }
    void add(const Ref<FieldBlock>& block) { add(block->children); }
    void add(const Ref<OpaqueBlock>& /*block*/) {}
};

// --- Deleted text

using Replacements = std::unordered_map<BlockId, Ref<Paragraph>>;

// The blocks with these paragraphs in the place of the ones with their IDs.
BlockList with(const Replacements& changed, const BlockList& blocks) {
    std::vector<Block> result(blocks.begin(), blocks.end());
    for (Block& block : result) {
        std::visit(
            [&]<class Node>(const Ref<Node>& node) {
                if constexpr (std::is_same_v<Node, Paragraph>) {
                    if (const auto found = changed.find(node->id); found != changed.end())
                        block = found->second;
                } else if constexpr (std::is_same_v<Node, Table>) {
                    Table table = *node;
                    for (Ref<Row>& held : table.rows) {
                        Row row = *held;
                        for (Ref<Cell>& each : row.cells) {
                            Cell cell = *each;
                            cell.children = with(changed, cell.children);
                            each = std::make_shared<const Cell>(std::move(cell));
                        }
                        held = std::make_shared<const Row>(std::move(row));
                    }
                    block = std::make_shared<const Table>(std::move(table));
                } else if constexpr (holdsBlocks<Node>) {
                    Node holder = *node;
                    holder.children = with(changed, holder.children);
                    block = std::make_shared<const Node>(std::move(holder));
                }
            },
            Block(block));
    }
    return BlockList(result);
}

// Takes the deleted text out of all paragraphs at once. The anchors do what they do when a ReplaceText
// deletes each piece (SPEC 6.1).
void deleteText(Document& content, const std::vector<Ref<Paragraph>>& paragraphs) {
    Replacements changed;
    std::unordered_map<BlockId, std::vector<DeletedText>> deleted;
    for (const Ref<Paragraph>& paragraph : paragraphs) {
        LeftText left = withoutDeleted(paragraph->text, paragraph->runs, paragraph->objects);
        if (left.deleted.empty())
            continue;
        Paragraph result;
        result.id = paragraph->id;
        setAttrs(result, attrsOf(*paragraph));
        result.text = std::move(left.content.text);
        result.runs = std::move(left.content.runs);
        result.objects = std::move(left.content.objects);
        changed.emplace(paragraph->id, std::make_shared<const Paragraph>(std::move(result)));
        deleted.emplace(paragraph->id, std::move(left.deleted));
    }
    if (changed.empty())
        return;

    std::vector<Ref<Story>> stories;
    for (const Ref<Story>& old : content.stories->all()) {
        Story story = *old;
        story.blocks = with(changed, story.blocks);
        stories.push_back(std::make_shared<const Story>(std::move(story)));
    }
    content.stories = std::make_shared<const StoryMap>(std::move(stories));

    std::vector<AnchorRecord> anchors;
    for (std::size_t i = 0; i < content.anchors->size(); ++i) {
        AnchorRecord record = content.anchors->at(i);
        const bool wasEmpty = record.anchor.start == record.anchor.end;
        for (Position* place : {&record.anchor.start, &record.anchor.end})
            if (const auto found = deleted.find(place->block); found != deleted.end())
                place->offset = offsetWithout(found->second, place->offset);
        const bool isLost = !wasEmpty && record.anchor.start == record.anchor.end;
        if (!isLost || record.anchor.kind == AnchorKind::OpaqueRange)
            anchors.push_back(std::move(record));
    }
    content.anchors = std::make_shared<const AnchorTable>(std::move(anchors));
}

// --- Deleted rows and cells, by steps

// The row without its deleted cells, each of which gives its width to the left neighbour, or else to the
// right one. Null if no cell is left.
Ref<Row> withoutCells(const Ref<Row>& row) {
    const auto isGoing = [](const Ref<Cell>& cell) { return isDeleted(cell->marks); };
    if (std::ranges::none_of(row->cells, isGoing))
        return row;
    std::vector<Ref<Cell>> cells;
    std::uint32_t spare = 0; // columns of cells that were first
    for (const Ref<Cell>& cell : row->cells) {
        const std::uint32_t span = cell->props->gridSpan.value_or(1);
        const auto widened = [](const Ref<Cell>& old, std::uint32_t by) {
            CellProps props = *old->props;
            props.gridSpan = props.gridSpan.value_or(1) + by;
            Cell result = *old;
            result.props = std::make_shared<const CellProps>(std::move(props));
            return std::make_shared<const Cell>(std::move(result));
        };
        if (!isGoing(cell))
            cells.push_back(spare > 0 ? widened(cell, std::exchange(spare, 0)) : cell);
        else if (cells.empty())
            spare += span;
        else
            cells.back() = widened(cells.back(), span);
    }
    if (cells.empty())
        return nullptr;
    Row result = *row;
    result.cells = std::move(cells);
    return std::make_shared<const Row>(std::move(result));
}

void deleteRows(Draft& draft, BlockId id) {
    const std::optional<BlockPath> path = findNode(draft.document(), id);
    if (!path)
        return; // it was in a row that is gone
    const Table& table = *std::get<Ref<Table>>(path->levels.front().node);
    std::vector<bool> isGoing;
    std::vector<Ref<Row>> rows;
    for (const Ref<Row>& row : table.rows) {
        const Ref<Row> left = isDeleted(row->marks) ? nullptr : withoutCells(row);
        isGoing.push_back(!left);
        rows.push_back(left ? left : row);
    }
    replaceRows(draft, id, withoutRows(rows, isGoing));
}

// --- The records of everything else

InlineSlice untracked(const std::u16string& text, const std::vector<Run>& runs,
                      const std::vector<InlineObject>& objects) {
    InlineSlice result{text, {}, objects};
    for (Run run : runs) {
        run.marks = nullptr;
        if (!result.runs.empty() && sameAttributes(result.runs.back(), run))
            result.runs.back().end = run.end;
        else
            result.runs.push_back(std::move(run));
    }
    for (InlineObject& object : result.objects) {
        const auto* field = std::get_if<Ref<Field>>(&object);
        if (!field || !isTracked((*field)->cached))
            continue;
        Field changed = **field;
        // Nothing points into a saved result, so its deleted text can simply go.
        const InlineSlice left =
            withoutDeleted(changed.cached.text, changed.cached.runs, changed.cached.objects).content;
        changed.cached = untracked(left.text, left.runs, left.objects);
        object = std::make_shared<const Field>(std::move(changed));
    }
    return result;
}

BlockList untracked(const BlockList& blocks);

Ref<Paragraph> untracked(const Ref<Paragraph>& paragraph) {
    if (!isTracked(*paragraph))
        return paragraph;
    Paragraph result = *paragraph;
    InlineSlice content = untracked(result.text, result.runs, result.objects);
    result.runs = std::move(content.runs);
    result.objects = std::move(content.objects);
    result.propsChange = nullptr;
    result.mark.marks = nullptr;
    if (result.mark.sectionBreak && result.mark.sectionBreak->propsChange) {
        SectionProps section = *result.mark.sectionBreak;
        section.propsChange = nullptr;
        result.mark.sectionBreak = std::make_shared<const SectionProps>(std::move(section));
    }
    return std::make_shared<const Paragraph>(std::move(result));
}
Ref<OpaqueBlock> untracked(const Ref<OpaqueBlock>& block) { return block; }
// Of a container, table, row or cell.
template <class Node> Ref<Node> untracked(const Ref<Node>& node) {
    Node result = *node;
    if constexpr (requires { result.propsChange; })
        result.propsChange = nullptr;
    if constexpr (requires { result.marks; })
        result.marks = nullptr;
    if constexpr (holdsBlocks<Node>)
        result.children = untracked(result.children);
    if constexpr (std::is_same_v<Node, Table>)
        for (Ref<Row>& row : result.rows)
            row = untracked(row);
    if constexpr (std::is_same_v<Node, Row>)
        for (Ref<Cell>& cell : result.cells)
            cell = untracked(cell);
    return std::make_shared<const Node>(std::move(result));
}

BlockList untracked(const BlockList& blocks) {
    std::vector<Block> result;
    for (const Block& block : blocks)
        result.push_back(std::visit([](const auto& node) { return Block(untracked(node)); }, block));
    return BlockList(result);
}

} // namespace

Ref<Paragraph> emptyWith(BlockId id) {
    Paragraph result;
    result.id = id;
    return std::make_shared<const Paragraph>(std::move(result));
}

void replaceRows(Draft& draft, BlockId id, const std::vector<Ref<Row>>& rows) {
    const std::optional<BlockPath> path = findNode(draft.document(), id);
    if (!path)
        return;
    if (!rows.empty()) {
        const std::size_t count = std::get<Ref<Table>>(path->levels.front().node)->rows.size();
        draft.add(ReplaceChildren{id, 0, count, rows});
        return;
    }
    std::vector<Block> rest;
    if (path->siblings()->size() == 1) { // no story or container may be empty
        rest.emplace_back(emptyWith(id));
    }
    draft.add(ReplaceChildren{parentOf(*path), path->levels.front().index, 1, rest});
}

LeftText withoutDeleted(const std::u16string& text, const std::vector<Run>& runs,
                        const std::vector<InlineObject>& objects) {
    LeftText result;
    std::uint32_t start = 0;
    std::uint32_t removed = 0;
    auto object = objects.begin();
    for (const Run& run : runs) {
        const std::u16string_view piece = std::u16string_view(text).substr(start, run.end - start);
        const auto next = object + std::ranges::count(piece, objectCharacter);
        if (isDeleted(run.marks)) {
            if (result.deleted.empty() || result.deleted.back().to != start)
                result.deleted.push_back({start, run.end, removed});
            else
                result.deleted.back().to = run.end;
            removed += run.end - start;
        } else {
            result.content.text += piece;
            result.content.objects.insert(result.content.objects.end(), object, next);
            Run left = run;
            left.end = run.end - start;
            appendRuns(result.content.runs, {left});
        }
        object = next;
        start = run.end;
    }
    return result;
}

std::uint32_t offsetWithout(const std::vector<DeletedText>& deleted, std::uint32_t offset) {
    const auto after = std::ranges::upper_bound(deleted, offset, {}, &DeletedText::from);
    if (after == deleted.begin())
        return offset;
    const DeletedText& last = *std::prev(after);
    const std::uint32_t inside = std::min(offset, last.to) - last.from; // of the last deleted piece
    return offset - last.before - inside;
}

void acceptChanges(Document& content) {
    Tracked all;
    for (const Ref<Story>& story : content.stories->all())
        all.add(story->blocks);
    if (!all.isAny)
        return;

    deleteText(content, all.paragraphs);
    Draft draft(content, {});
    for (const BlockId table : all.tables)
        deleteRows(draft, table);
    // shortcut: one join per deleted mark, each of which copies the text so far and walks the document:
    // 20,000 of them with long paragraphs take about 8 s. Join them in one pass at the latest for accepting
    // and rejecting changes (M1.11).
    for (const Ref<Paragraph>& paragraph : all.paragraphs | std::views::reverse)
        if (isDeleted(paragraph->mark.marks))
            removeParagraphMark(draft, paragraph->id);
    content = draft.document();

    std::vector<Ref<Story>> stories;
    for (const Ref<Story>& story : content.stories->all()) {
        Story changed = *story;
        changed.blocks = untracked(changed.blocks);
        stories.push_back(std::make_shared<const Story>(std::move(changed)));
    }
    content.stories = std::make_shared<const StoryMap>(std::move(stories));
}

} // namespace de
