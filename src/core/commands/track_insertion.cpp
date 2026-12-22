#include "core/commands/draft.h"
#include "core/commands/revisions.h"
#include "core/edit/block_path.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

// Inserting blocks with tracking on (SPEC 6.4), so that accepting gives what the same without tracking does,
// and rejecting gives what was there before.

namespace de {

namespace {

bool isTable(const Block& block) { return std::holds_alternative<Ref<Table>>(block); }

// What will be before a place in its paragraph and list once all deletions are accepted.
struct Before {
    bool isText = false;   // in the same paragraph
    std::size_t index = 0; // otherwise, that of the first block that will be gone or part of the paragraph
};

Before beforeOf(const BlockPath& path, std::uint32_t offset) {
    Before result{false, path.levels.front().index};
    std::uint32_t begin = 0;
    for (const Run& run : std::get<Ref<Paragraph>>(path.levels.front().node)->runs) {
        result.isText = result.isText || (begin < offset && !isDeleted(run));
        begin = run.end;
    }
    const BlockList& siblings = *path.siblings();
    for (; !result.isText && result.index > 0; --result.index) {
        const Block& previous = siblings.at(result.index - 1);
        if (willGo(previous))
            continue;
        const auto* paragraph = std::get_if<Ref<Paragraph>>(&previous);
        if (!paragraph || !(*paragraph)->mark.marks || !(*paragraph)->mark.marks->deleted)
            break;
        result.isText = true;
    }
    return result;
}

// The place with the indexes that the containers around it will have.
BlockPath afterDeletions(BlockPath path) {
    for (std::size_t i = 1; i < path.levels.size(); ++i) {
        const BlockPath container{{path.levels.begin() + static_cast<std::ptrdiff_t>(i), path.levels.end()},
                                  path.story};
        const BlockList* siblings = container.siblings();
        std::size_t& index = path.levels[i].index;
        while (siblings && index > 0 && willGo(siblings->at(index - 1)))
            --index;
    }
    return path;
}

// Whether the paragraph at the index will go, and a table then comes in its place.
bool leavesTable(const BlockList& siblings, std::size_t index) {
    if (!willGo(siblings.at(index)))
        return false;
    while (index < siblings.size() && willGo(siblings.at(index)))
        ++index;
    return index < siblings.size() && isTable(siblings.at(index));
}

} // namespace

template <class Node> Ref<Node> Revisions::insertedNode(const Ref<Node>& node) {
    if constexpr (std::is_same_v<Node, OpaqueBlock>) {
        return node;
    } else {
        Node result = *node;
        if constexpr (std::is_same_v<Node, Paragraph>) {
            for (Run& run : result.runs)
                run.marks = onlyInserted_;
            result.mark.marks = onlyInserted_;
        } else if constexpr (holdsBlocks<Node>) {
            std::vector<Block> children;
            children.reserve(result.children.size());
            for (const Block& child : result.children)
                children.push_back(
                    std::visit([this](const auto& each) { return Block(this->insertedNode(each)); }, child));
            result.children = BlockList(children);
        } else if constexpr (std::is_same_v<Node, Table>) {
            for (Ref<Row>& row : result.rows)
                row = insertedNode(row);
        } else {
            static_assert(std::is_same_v<Node, Row>);
            result.marks = onlyInserted_;
            for (Ref<Cell>& cell : result.cells)
                cell = insertedNode(cell);
        }
        return std::make_shared<const Node>(std::move(result));
    }
}

Block Revisions::inserted(const Block& block) {
    if (!isOn())
        return block;
    if (!onlyInserted_)
        onlyInserted_ = insertedMark();
    return std::visit([this](const auto& node) { return Block(this->insertedNode(node)); }, block);
}

Ref<Row> Revisions::inserted(const Ref<Row>& row) {
    if (!isOn())
        return row;
    if (!onlyInserted_)
        onlyInserted_ = insertedMark();
    return insertedNode(row);
}

bool Revisions::isBehindText(const Document& document, Position place) {
    const std::optional<BlockPath> path = findNode(document, place.block);
    return path && beforeOf(*path, place.offset).isText;
}

std::optional<Position> Revisions::insertBlocks(Draft& draft, const Paragraph& like,
                                                std::vector<Block> blocks, bool openEnd, bool keepsApart,
                                                IdSource& ids) {
    leaveControls(draft);
    const Position caret = draft.caret();
    std::optional<BlockPath> path = findNode(draft.document(), caret.block);
    const Ref<Paragraph> target = findParagraph(draft.document(), caret.block);
    if (!path || !target || blocks.empty())
        return {};
    const BlockList& siblings = *path->siblings();
    const std::size_t index = path->levels.front().index;
    const ParentId parent = parentOf(*path);

    const Before before = beforeOf(*path, caret.offset);
    path->levels.front().index = before.index;
    const bool isBehindTable = keepsApart && before.index > 0 && isTable(siblings.at(before.index - 1));
    // Whether a paragraph stays before the blocks when all is accepted.
    const bool isKept =
        before.isText || isBehindTable || !mayGoFromStart(afterDeletions(*path), blocks.front());

    const auto* firstBlock = std::get_if<Ref<Paragraph>>(&blocks.front());
    const Ref<Paragraph> first = firstBlock ? *firstBlock : nullptr;
    const auto* lastBlock = openEnd ? std::get_if<Ref<Paragraph>>(&blocks.back()) : nullptr;
    const Ref<Paragraph> last = lastBlock ? *lastBlock : nullptr;
    if (isTable(blocks.back()) && leavesTable(siblings, index)) {
        // Only this end keeps it apart from the next one.
        Paragraph between;
        between.id = ids.next<BlockId>();
        between.mark.marks = insertedMark();
        blocks.emplace_back(std::make_shared<const Paragraph>(std::move(between)));
    }

    ParagraphAttrs rest = formatted(attrsOf(*target), last && !last->text.empty() ? last->props : like.props);
    const bool isSplit = caret.offset > 0 || (isKept && !first);
    BlockId restId = target->id;
    ParagraphAttrs half = attrsOf(*target);
    half.mark = {half.mark.props, insertedMark(), nullptr};
    if (first && !before.isText) {
        half = formatted(std::move(half), first->props); // it is empty but for deleted text
    } else if (!first && !isKept) {
        // Accepted, nothing stays here, and rejected, the two halves are one again: only an end that is both
        // inserted and deleted does that.
        half.mark.marks = deletedMarks(half.mark.marks);
    } else if (!first && !before.isText && keepsApart) {
        half = formatted(std::move(half), emptyOf<ParagraphProps>()); // it only keeps blocks apart
        half.mark.props = emptyOf<RunProps>();
        if (caret.offset == 0)
            half.propsChange = nullptr;
    }
    if (isSplit) {
        restId = ids.next<BlockId>();
        draft.add(SplitParagraph{target->id, caret.offset, half, rest, restId});
    } else if (!last && *rest.props != *target->props) {
        draft.add(SetBlockAttrs{target->id, rest});
    }
    draft.add(ReplaceChildren{parent, index + (isSplit ? 1 : 0), 0, std::move(blocks)});
    draft.moveCaret({restId, 0});
    if (last) {
        draft.moveCaret({last->id, static_cast<std::uint32_t>(last->text.size())});
        draft.add(JoinParagraphs{last->id, restId, std::move(rest)});
    }
    if (!first || !isSplit)
        return {};
    half.mark = findParagraph(draft.document(), first->id)->mark;
    draft.add(JoinParagraphs{target->id, first->id, std::move(half)});
    return caret;
}

} // namespace de
