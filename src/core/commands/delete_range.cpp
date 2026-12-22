#include "core/commands/draft.h"
#include "core/edit/block_path.h"
#include "core/model/walk.h"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <iterator>
#include <memory>
#include <ranges>
#include <span>
#include <type_traits>
#include <utility>
#include <variant>

// Deleting any range between two places of a story: first the text in the two paragraphs at its ends, then in
// one step all that lies between them, and last the paragraph marks that still separate what is left.

namespace de {

namespace {

// Whether the block starts or ends with a paragraph, looking into containers (SPEC 4.3, rule 1).
bool startsWithParagraph(const Block& block) {
    if (const auto* wrapper = std::get_if<Ref<Wrapper>>(&block))
        return startsWithParagraph((*wrapper)->children.front());
    return std::holds_alternative<Ref<Paragraph>>(block) || std::holds_alternative<Ref<FieldBlock>>(block);
}
// Every container ends with one, so there is no need to look.
bool endsWithParagraph(const Block& block) {
    return !std::holds_alternative<Ref<Table>>(block) && !std::holds_alternative<Ref<OpaqueBlock>>(block);
}

// --- What lies between the ends

// The way from a node down to a paragraph that holds an end of the range: the index at each level. Empty at
// the paragraph itself.
using Way = std::span<const std::size_t>;

// The part of a node that is selected: from this way on, and up to that one. Nothing: from its start, or to
// its end.
struct Part {
    std::optional<Way> from, to;
};

// The part of the child at `index`, one of those from the first to the last that are selected in some way.
Part partOf(const Part& part, std::size_t index) {
    const auto inside = [index](const std::optional<Way>& way) {
        return way && way->front() == index ? std::optional(way->subspan(1)) : std::nullopt;
    };
    return {inside(part.from), inside(part.to)};
}

// Builds the tree without what is selected. The paragraphs with the ends are left as they are.
class Clearing {
public:
    // The blocks that take the place of those from the first end, or the start, to the last end.
    std::vector<Block> blocks(const BlockList& list, const Part& part) {
        const std::size_t first = part.from ? part.from->front() : 0;
        const std::size_t last = part.to ? part.to->front() : list.size() - 1;
        const std::size_t covered = first + (part.from ? 1 : 0); // up to here the first end reaches
        const std::size_t count = last + (part.to ? 0 : 1) - covered;

        std::vector<Block> result;
        if (part.from)
            result.push_back(cleared(list.at(first), partOf(part, first)));
        const auto begin = std::next(list.begin(), static_cast<std::ptrdiff_t>(covered));
        const std::vector<Block> between(begin, std::next(begin, static_cast<std::ptrdiff_t>(count)));
        const Block* next = part.to ? &list.at(last) : nullptr;
        if (const Ref<Paragraph> rest = restOf(between, result.empty() ? nullptr : &result.back(), next)) {
            result.push_back(rest);
            if (next)
                leftBefore.push_back(rest->id);
        }
        if (next)
            result.push_back(cleared(*next, partOf(part, last)));
        return result;
    }

    // Rows or cells: all of them stay.
    template <class Node> std::vector<Ref<Node>> nodes(const std::vector<Ref<Node>>& list, const Part& part) {
        std::vector<Ref<Node>> result(
            std::next(list.begin(), static_cast<std::ptrdiff_t>(part.from ? part.from->front() : 0)),
            part.to ? std::next(list.begin(), static_cast<std::ptrdiff_t>(part.to->front() + 1))
                    : list.end());
        std::size_t index = part.from ? part.from->front() : 0;
        for (Ref<Node>& each : result)
            each = cleared(each, partOf(part, index++));
        return result;
    }

    // Paragraphs left before the block with the last end, the outermost first. Their marks are selected.
    std::vector<BlockId> leftBefore;

private:
    Block cleared(const Block& block, const Part& part) {
        return std::visit([&](const auto& node) { return Block(cleared(node, part)); }, block);
    }
    // The very same node if nothing in it changes.
    template <class Node> Ref<Node> cleared(const Ref<Node>& node, [[maybe_unused]] const Part& part) {
        if constexpr (isLeaf<Node>) {
            return node;
        } else {
            Node copy = *node;
            if constexpr (holdsBlocks<Node>) {
                const std::vector<Block> now = blocks(node->children, part);
                const std::size_t first = part.from ? part.from->front() : 0;
                const std::size_t end = part.to ? part.to->front() + 1 : node->children.size();
                const auto old = std::next(node->children.begin(), static_cast<std::ptrdiff_t>(first));
                if (now.size() == end - first && std::equal(now.begin(), now.end(), old, sameNode))
                    return node;
                copy.children = node->children.splice(first, end - first, now);
            } else if constexpr (std::is_same_v<Node, Table>) {
                if (!replace(copy.rows, part))
                    return node;
            } else {
                if (!replace(copy.cells, part))
                    return node;
            }
            return std::make_shared<const Node>(std::move(copy));
        }
    }
    // Whether anything changed.
    template <class Node> bool replace(std::vector<Ref<Node>>& list, const Part& part) {
        const std::vector<Ref<Node>> now = nodes(list, part);
        const auto old = list.begin() + static_cast<std::ptrdiff_t>(part.from ? part.from->front() : 0);
        const bool isChanged = !std::equal(now.begin(), now.end(), old);
        std::ranges::copy(now, old);
        return isChanged;
    }

    // The empty paragraph that stays for fully selected neighbours, or null if none needs to. It has the ID
    // of the first paragraph in them, so positions in all of them meet in it. `previous` and `next` are the
    // blocks around them that are not fully selected.
    static Ref<Paragraph> restOf(const std::vector<Block>& between, const Block* previous,
                                 const Block* next) {
        std::vector<const Paragraph*> all, direct;
        for (const Block& each : between) {
            if (const auto* paragraph = std::get_if<Ref<Paragraph>>(&each))
                direct.push_back(paragraph->get());
            walk(BlockList::Entry{blockId(each), each}, [&all](BlockId /*id*/, const Paragraph* paragraph) {
                if (paragraph)
                    all.push_back(paragraph);
            });
        }
        if (all.empty())
            return nullptr;
        const auto isParagraph = [](const Block& block) {
            return std::holds_alternative<Ref<Paragraph>>(block);
        };
        const bool isNeeded =
            previous ? (next ? !isParagraph(*previous) && isParagraph(*next)
                             : !direct.empty() || !endsWithParagraph(*previous))
                     : !next || isParagraph(*next) || !direct.empty() || !startsWithParagraph(*next);
        if (!isNeeded)
            return nullptr;

        // As if the marks went one by one from the last to the first: each paragraph is empty, so joining
        // takes the look of the second one, and before a table or container only the first one can stay.
        const Paragraph& like = direct.empty() ? *all.back() : next ? *direct.front() : *direct.back();
        if (between.size() == 1 && !direct.empty() && like.text.empty() && !like.mark.marks)
            return std::get<Ref<Paragraph>>(between.front()); // it is already what stays
        Paragraph result;
        result.id = all.front()->id;
        setAttrs(result, attrsOf(like));
        result.mark.marks = nullptr;
        return std::make_shared<const Paragraph>(std::move(result));
    }
};

std::vector<std::size_t> wayTo(const BlockPath& path) {
    std::vector<std::size_t> result;
    for (const BlockPath::Level& level : path.levels | std::views::reverse)
        result.push_back(level.index);
    return result;
}

// Clears what lies between two paragraphs of one story, the first before the second. Returns the paragraphs
// before the block with the second whose marks are selected, the outermost first.
std::vector<BlockId> clearBetween(Draft& draft, BlockId from, BlockId to) {
    const std::optional<BlockPath> fromPath = findNode(draft.document(), from);
    const std::optional<BlockPath> toPath = findNode(draft.document(), to);
    if (!fromPath || !toPath)
        return {};
    const std::vector<std::size_t> fromWay = wayTo(*fromPath);
    const std::vector<std::size_t> toWay = wayTo(*toPath);
    std::size_t depth = 0; // of the innermost node that holds both
    while (fromWay[depth] == toWay[depth])
        ++depth;
    const std::size_t first = fromWay[depth];
    const std::size_t end = toWay[depth] + 1;
    const Part part{Way(fromWay).subspan(depth), Way(toWay).subspan(depth)};

    Clearing clearing;
    const auto replaceBlocks = [&](const BlockList& list, const ParentId& parent) {
        const auto begin = std::next(list.begin(), static_cast<std::ptrdiff_t>(first));
        const std::vector<Block> old(begin, std::next(begin, static_cast<std::ptrdiff_t>(end - first)));
        replaceChanged(draft, parent, first, old, clearing.blocks(list, part), sameNode);
    };
    const auto replaceNodes = [&](const auto& list, const ParentId& parent) {
        const auto begin = list.begin() + static_cast<std::ptrdiff_t>(first);
        const std::remove_cvref_t<decltype(list)> old(begin,
                                                      begin + static_cast<std::ptrdiff_t>(end - first));
        replaceChanged(draft, parent, first, old, clearing.nodes(list, part), std::equal_to<>());
    };
    if (depth == 0) {
        replaceBlocks(fromPath->story->blocks, fromPath->story->id);
        return clearing.leftBefore;
    }
    std::visit(
        [&]([[maybe_unused]] const auto& node) {
            using Node = std::remove_cvref_t<decltype(*node)>;
            if constexpr (holdsBlocks<Node>)
                replaceBlocks(node->children, node->id);
            else if constexpr (!isLeaf<Node>)
                replaceNodes(childrenOf(*node), node->id);
        },
        fromPath->levels[fromPath->levels.size() - depth].node);
    return clearing.leftBefore;
}

// --- Field markers

PairCounts pairsIn(const Story& story) {
    PairCounts result;
    walk(story.blocks, [&result](BlockId /*id*/, const Paragraph* paragraph) {
        if (paragraph)
            countPairs(paragraph->objects, result);
    });
    return result;
}

bool isTable(const Block& block) { return std::holds_alternative<Ref<Table>>(block); }

} // namespace

bool willGo(const Block& block) {
    const auto isDeleted = [](const Ref<RevisionMarks>& marks) { return marks && marks->deleted; };
    if (const auto* paragraph = std::get_if<Ref<Paragraph>>(&block))
        return isDeleted((*paragraph)->mark.marks) && isAllDeleted(**paragraph);
    const auto* table = std::get_if<Ref<Table>>(&block);
    return table && !(*table)->rows.empty() &&
           std::ranges::all_of((*table)->rows, [&isDeleted](const Ref<Row>& row) {
               return isDeleted(row->marks) ||
                      (!row->cells.empty() && std::ranges::all_of(row->cells, isDeleted, &Cell::marks));
           });
}

bool isInsertedTable(const Block& block) {
    const auto* table = std::get_if<Ref<Table>>(&block);
    return table && !(*table)->rows.empty() && std::ranges::all_of((*table)->rows, [](const Ref<Row>& row) {
               return row->marks && row->marks->inserted;
           });
}

void countPairs(const std::vector<InlineObject>& objects, PairCounts& counts) {
    for (const InlineObject& object : objects) {
        if (const auto* opaque = std::get_if<Ref<OpaqueInline>>(&object)) {
            if ((*opaque)->role != MarkerRole::None)
                ++counts[(*opaque)->pair];
        } else if (const auto* field = std::get_if<Ref<Field>>(&object)) {
            countPairs((*field)->cached.objects, counts);
        }
    }
}

std::optional<Position> startOf(const Block& block) {
    std::optional<Position> first;
    walk(BlockList::Entry{blockId(block), block}, [&first](BlockId id, const Paragraph* paragraph) {
        if (paragraph && !first)
            first = Position{id, 0};
    });
    return first;
}

ParentId parentOf(const BlockPath& path) {
    return path.levels.size() == 1
               ? ParentId(path.story->id)
               : std::visit([](const auto& node) { return ParentId(node->id); }, path.levels[1].node);
}

bool mayGoFromStart(const BlockPath& path, const Block& next) {
    for (std::size_t i = 0; i + 1 < path.levels.size() && path.levels[i].index == 0; ++i) {
        const TreeNode& parent = path.levels[i + 1].node;
        if (std::holds_alternative<Ref<FieldBlock>>(parent))
            return startsWithParagraph(next);
        if (!std::holds_alternative<Ref<Wrapper>>(parent))
            break;
    }
    return true;
}

std::optional<bool> insertBlocks(Draft& draft, const std::vector<Block>& blocks, IdSource& ids,
                                 bool mustSplit) {
    const Position caret = draft.caret();
    const std::optional<BlockPath> path = findNode(draft.document(), caret.block);
    const Ref<Paragraph> paragraph = findParagraph(draft.document(), caret.block);
    if (!path || !paragraph)
        return {};
    const bool isSplit = mustSplit || caret.offset > 0 || !mayGoFromStart(*path, blocks.front());
    BlockId rest = caret.block;
    if (isSplit) {
        const ParagraphAttrs second = attrsOf(*paragraph);
        ParagraphAttrs first = second;
        first.mark = {first.mark.props, nullptr, nullptr};
        if (mustSplit && caret.offset == 0)
            first = {}; // it only keeps the blocks apart from what is before them
        rest = ids.next<BlockId>();
        draft.add(SplitParagraph{caret.block, caret.offset, first, second, rest});
    }
    draft.add(ReplaceChildren{parentOf(*path), path->levels.front().index + (isSplit ? 1 : 0), 0, blocks});
    draft.moveCaret({rest, 0});
    return isSplit;
}

void deleteLoneMarkers(Draft& draft, const Document& before) {
    const std::optional<BlockPath> path =
        draft.touchesMarkers() ? findNode(draft.document(), draft.caret().block) : std::nullopt;
    if (!path)
        return;
    const PairCounts complete = pairsIn(*before.stories->find(path->story->id));
    for (bool isDone = false; !isDone;) {
        isDone = true;
        const Ref<Story> story = draft.document().stories->find(path->story->id);
        const PairCounts left = pairsIn(*story);
        const auto isBroken = [&](const InlineObject& object) {
            PairCounts own;
            countPairs({object}, own);
            return std::ranges::any_of(own, [&](const auto& pair) {
                const auto all = complete.find(pair.first);
                return all != complete.end() && left.at(pair.first) != all->second; // else it is a new field
            });
        };
        walk(story->blocks, [&](BlockId id, const Paragraph* paragraph) {
            if (!paragraph)
                return;
            std::size_t object = paragraph->objects.size();
            for (std::size_t i = paragraph->text.size(); object > 0 && i-- > 0;) {
                if (paragraph->text[i] != objectCharacter || !isBroken(paragraph->objects[--object]))
                    continue;
                const auto offset = static_cast<std::uint32_t>(i);
                draft.add(ReplaceText{id, offset, offset + 1});
                isDone = false;
            }
        });
    }
}

JoinParagraphs joinOf(const Paragraph& first, const Paragraph& second) {
    return joinOf(first, second, first.text.empty());
}

JoinParagraphs joinOf(const Paragraph& first, const Paragraph& second, bool isFirstEmpty) {
    ParagraphAttrs result = attrsOf(isFirstEmpty ? second : first);
    result.mark = second.mark;
    return {first.id, second.id, result};
}

void removeParagraphMark(Draft& draft, BlockId id, bool overDeleted) {
    const std::optional<BlockPath> path = findNode(draft.document(), id);
    if (!path || !std::holds_alternative<Ref<Paragraph>>(path->levels.front().node))
        return;
    const Paragraph& paragraph = *std::get<Ref<Paragraph>>(path->levels.front().node);
    const BlockList& siblings = *path->siblings();
    const std::size_t index = path->levels.front().index;
    const Block* next = index + 1 < siblings.size() ? &siblings.at(index + 1) : nullptr;
    if (const auto* second = next ? std::get_if<Ref<Paragraph>>(next) : nullptr) {
        draft.add(
            joinOf(paragraph, **second, overDeleted ? isAllDeleted(paragraph) : paragraph.text.empty()));
    } else if (next && paragraph.text.empty() && mayGoFromStart(*path, *next)) {
        // What was at its start stays before what comes next once tables that may go again are gone.
        std::size_t old = index + 1;
        while (old + 1 < siblings.size() && isInsertedTable(siblings.at(old)))
            ++old;
        const bool isCaretHere = draft.caret().block == id;
        draft.add(ReplaceChildren{parentOf(*path), index, 1, {}, startOf(siblings.at(old))});
        if (const std::optional<Position> start = startOf(*next); start && isCaretHere)
            draft.moveCaret(*start);
    } else if (paragraph.mark.marks) {
        ParagraphAttrs untracked = attrsOf(paragraph);
        untracked.mark.marks = nullptr;
        draft.add(SetBlockAttrs{id, untracked});
    }
}

bool isLastBetweenTables(const Document& document, BlockId id) {
    const std::optional<BlockPath> path = findNode(document, id);
    const Ref<Paragraph> paragraph = findParagraph(document, id);
    if (!path || !paragraph || !isAllDeleted(*paragraph))
        return false;
    const BlockList& siblings = *path->siblings();
    std::size_t before = path->levels.front().index;
    while (before > 0 && willGo(siblings.at(before - 1)))
        --before;
    if (before == 0 || !isTable(siblings.at(before - 1)))
        return false;
    std::size_t after = path->levels.front().index + 1;
    while (after < siblings.size() && willGo(siblings.at(after)))
        ++after;
    return after < siblings.size() && isTable(siblings.at(after));
}

bool mayGoIfEmpty(const Document& document, BlockId id, bool overDeleted) {
    const std::optional<BlockPath> path = findNode(document, id);
    if (!path)
        return false;
    const BlockList& siblings = *path->siblings();
    const std::size_t index = path->levels.front().index;
    if (index + 1 == siblings.size())
        return false;
    const Block& next = siblings.at(index + 1);
    const bool isBetweenTables = overDeleted ? isLastBetweenTables(document, id)
                                             : index > 0 && isTable(siblings.at(index - 1)) && isTable(next);
    return !isBetweenTables && (std::holds_alternative<Ref<Paragraph>>(next) || mayGoFromStart(*path, next));
}

void removeEmptyParagraph(Draft& draft, BlockId id) {
    const Ref<Paragraph> paragraph = findParagraph(draft.document(), id);
    if (paragraph && paragraph->text.empty() && mayGoIfEmpty(draft.document(), id))
        removeParagraphMark(draft, id);
}

bool coversStory(const Document& document, const Range& range) {
    const auto& [from, to] = range;
    if (from.block == to.block || from.offset > 0)
        return false;
    const Ref<Paragraph> last = findParagraph(document, to.block);
    return last && to.offset >= last->text.size() && !placeBefore(document, from.block) &&
           !placeAfter(document, to.block);
}

bool deleteStory(Draft& draft, const Range& range) {
    if (!coversStory(draft.document(), range))
        return false;
    const auto& [from, to] = range;
    const std::optional<BlockPath> path = findNode(draft.document(), from.block);
    const Ref<Paragraph> last = findParagraph(draft.document(), to.block);
    if (!path || !last)
        return false;
    const BlockList& all = path->story->blocks;
    Paragraph rest;
    rest.id = from.block; // so that positions in it stay
    setAttrs(rest, attrsOf(*last));
    draft.add(ReplaceChildren{path->story->id, 0, all.size(),
                              std::vector<Block>{std::make_shared<const Paragraph>(std::move(rest))}});
    draft.moveCaret({from.block, 0});
    return true;
}

void deleteRange(Draft& draft, const Range& range, bool overDeleted) {
    const auto& [from, to] = range;
    const std::optional<BlockPath> path = findNode(draft.document(), from.block);
    if (!path || range.isEmpty())
        return;
    const Document before = draft.document();
    if (from.block == to.block) {
        draft.add(ReplaceText{from.block, from.offset, to.offset});
        deleteLoneMarkers(draft, before);
    } else {
        const auto length =
            static_cast<std::uint32_t>(std::get<Ref<Paragraph>>(path->levels.front().node)->text.size());
        if (to.offset > 0)
            draft.add(ReplaceText{to.block, 0, to.offset});
        if (from.offset < length)
            draft.add(ReplaceText{from.block, from.offset, length});
        const std::vector<BlockId> left = clearBetween(draft, from.block, to.block);
        // Before the marks go, since a paragraph with nothing else is empty for the join.
        deleteLoneMarkers(draft, before);
        // From the last mark to the first, as SPEC 6.5 says: whether one can go depends on what is behind it.
        for (const BlockId& each : left | std::views::reverse)
            removeParagraphMark(draft, each, overDeleted);
        removeParagraphMark(draft, from.block, overDeleted);
    }
}

Draft withoutRange(const Document& document, const Range& range, bool isSelection, bool overDeleted) {
    Draft result(document, range.from);
    if (!isSelection || !deleteStory(result, range))
        deleteRange(result, range, overDeleted);
    return result;
}

void leaveControls(Draft& draft) {
    Position caret = draft.caret();
    for (const Anchor& anchor : draft.document().anchors->anchors())
        if (anchor.kind == AnchorKind::InlineWrapper && anchor.start.block == caret.block &&
            anchor.start.offset < caret.offset && draft.caret().offset < anchor.end.offset)
            caret.offset = anchor.start.offset;
    draft.moveCaret(caret);
}

} // namespace de
