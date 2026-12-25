#include "core/edit/block_path.h"

#include "core/text/legal_text.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <span>
#include <type_traits>
#include <utility>

namespace de {

namespace {

using Levels = std::vector<BlockPath::Level>;

// Each search fills `levels` from the node found outwards. They recurse with the nesting of blocks, which
// importers and commands cap (SPEC 5.5, 8.6).
bool findIn(const BlockList& list, BlockId id, Levels& levels);

template <class Node> bool findAt(const std::vector<Ref<Node>>& nodes, BlockId id, Levels& levels);

// MSVC calls a parameter unused if only discarded branches read it.
template <class Node>
bool findInside([[maybe_unused]] const Ref<Node>& node, [[maybe_unused]] BlockId id,
                [[maybe_unused]] Levels& levels) {
    if constexpr (isLeaf<Node>)
        return false;
    else if constexpr (holdsBlocks<Node>)
        return findIn(node->children, id, levels);
    else
        return findAt(childrenOf(*node), id, levels);
}

template <class Node> bool findAt(const std::vector<Ref<Node>>& nodes, BlockId id, Levels& levels) {
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (nodes[i]->id == id || findInside(nodes[i], id, levels)) {
            levels.push_back({nodes[i], i});
            return true;
        }
    }
    return false;
}

TreeNode nodeOf(const Block& block) {
    return std::visit([](const auto& node) { return TreeNode(node); }, block);
}

constexpr std::size_t nearChunks = 3; // a list of no more is searched as a whole

// Where in a long list the last search of this thread ended. Steps and commands go through a document in
// order, so the next block is mostly near it: without this, a pass over all blocks would take time by the
// square of their number. It is only a guess, for any list, and never changes what is found, as long as IDs
// are unique.
thread_local std::size_t lastIndex = 0;

void rememberIndex(const BlockList& list, std::size_t index) {
    if (list.chunks().size() > nearChunks) // a short one inside a long one would spoil the guess for that
        lastIndex = index;
}

// Looks only at the IDs of a container's own children, so that a big table in it costs nothing.
bool findChild(const Block& block, BlockId id, Levels& levels) {
    return std::visit(
        [&]([[maybe_unused]] const auto& node) {
            if constexpr (holdsBlocks<std::remove_cvref_t<decltype(*node)>>) {
                if (const Block* found = node->children.find(id)) {
                    levels.push_back({nodeOf(*found), node->children.indexOf(id)});
                    return true;
                }
            }
            return false;
        },
        block);
}

// Whether the node is in the chunks around `lastIndex`, or a child of a container there.
bool findNear(const BlockList& list, BlockId id, Levels& levels) {
    std::span<const Ref<BlockList::Chunk>> chunks = list.chunks();
    if (chunks.size() <= nearChunks)
        return false;
    std::size_t start = 0;
    while (chunks.size() > 2 && start + chunks[0]->size() + chunks[1]->size() <= lastIndex) {
        start += chunks[0]->size();
        chunks = chunks.subspan(1);
    }
    chunks = chunks.first(std::min(nearChunks, chunks.size()));
    for (const bool isInside : {false, true}) {
        std::size_t index = start;
        for (const Ref<BlockList::Chunk>& chunk : chunks) {
            for (const BlockList::Entry& entry : *chunk) {
                if (isInside ? findChild(entry.block, id, levels) : entry.id == id) {
                    levels.push_back({nodeOf(entry.block), index});
                    lastIndex = index;
                    return true;
                }
                ++index;
            }
        }
    }
    return false;
}

bool findIn(const BlockList& list, BlockId id, Levels& levels) {
    if (findNear(list, id, levels))
        return true;
    // First the IDs of the list itself: they are contiguous, so this reads no node.
    if (const Block* found = list.find(id)) {
        levels.push_back({nodeOf(*found), list.indexOf(id)});
        rememberIndex(list, levels.back().index);
        return true;
    }
    std::size_t index = 0;
    for (const Block& block : list) {
        const bool found = std::visit(
            [&](const auto& node) {
                if (!findInside(node, id, levels))
                    return false;
                levels.push_back({node, index});
                return true;
            },
            block);
        if (found) {
            rememberIndex(list, index);
            return true;
        }
        ++index;
    }
    return false;
}

Block blockOf(const TreeNode& node) {
    return std::visit(
        []([[maybe_unused]] const auto& held) {
            if constexpr (std::is_convertible_v<decltype(held), Block>)
                return Block(held);
            else
                return Block(); // a row or a cell, which no list holds
        },
        node);
}

// The list with other children in the place of `count`; those of another kind count as none.
BlockList spliced(const BlockList& list, std::size_t index, std::size_t count, const Children& children) {
    const auto* added = std::get_if<std::vector<Block>>(&children);
    return list.splice(index, count, added ? std::span<const Block>(*added) : std::span<const Block>());
}
template <class Node>
std::vector<Ref<Node>> spliced(std::vector<Ref<Node>> list, std::size_t index, std::size_t count,
                               const Children& children) {
    const auto from = list.begin() + static_cast<std::ptrdiff_t>(index);
    const auto to = list.erase(from, from + static_cast<std::ptrdiff_t>(count));
    if (const auto* added = std::get_if<std::vector<Ref<Node>>>(&children))
        list.insert(to, added->begin(), added->end());
    return list;
}

// Puts the story with other blocks in its place. Does not copy the old list, which takes time in a long one.
void replaceBlocks(Document& document, const Story& story, BlockList blocks) {
    // Every member, so that a new one does not compile here.
    const auto& [id, kind, old, docxId, numberLook, hasNumber] = story;
    replaceStory(
        document, id,
        std::make_shared<const Story>(Story{id, kind, std::move(blocks), docxId, numberLook, hasNumber}));
}

} // namespace

const BlockList* BlockPath::siblings() const {
    if (levels.empty())
        return nullptr;
    if (levels.size() == 1)
        return &story->blocks;
    return std::visit(
        []([[maybe_unused]] const auto& parent) -> const BlockList* {
            if constexpr (holdsBlocks<std::remove_cvref_t<decltype(*parent)>>)
                return &parent->children;
            else
                return nullptr;
        },
        levels[1].node);
}

std::optional<BlockPath> findNode(const Document& document, BlockId id) {
    BlockPath result;
    for (const Ref<Story>& story : document.stories->all()) {
        if (findIn(story->blocks, id, result.levels)) {
            result.story = story;
            return result;
        }
    }
    return std::nullopt;
}

void replaceStory(Document& document, StoryId id, const Ref<Story>& story) {
    document.stories = std::make_shared<const StoryMap>(document.stories->with(id, story));
}

void replaceNode(Document& document, const BlockPath& path, TreeNode changed) {
    for (std::size_t i = 1; i < path.levels.size(); ++i) {
        const std::size_t index = path.levels[i - 1].index;
        changed = std::visit(
            [&](const auto& old) {
                auto copy = *old;
                using Node = decltype(copy);
                if constexpr (holdsBlocks<Node>)
                    copy.children = copy.children.replace(index, blockOf(changed));
                else if constexpr (std::is_same_v<Node, Table>)
                    copy.rows[index] = std::get<Ref<Row>>(changed);
                else if constexpr (std::is_same_v<Node, Row>)
                    copy.cells[index] = std::get<Ref<Cell>>(changed);
                return TreeNode(std::make_shared<const Node>(std::move(copy)));
            },
            path.levels[i].node);
    }
    replaceBlocks(document, *path.story,
                  path.story->blocks.replace(path.levels.back().index, blockOf(changed)));
}

void replaceChildren(Document& document, const BlockPath& parent, std::size_t index, std::size_t count,
                     const Children& children) {
    if (parent.levels.empty()) {
        replaceBlocks(document, *parent.story, spliced(parent.story->blocks, index, count, children));
        return;
    }
    TreeNode changed = std::visit(
        [&](const auto& old) {
            auto copy = *old;
            using Node = decltype(copy);
            if constexpr (holdsBlocks<Node>)
                copy.children = spliced(copy.children, index, count, children);
            else if constexpr (std::is_same_v<Node, Table>)
                copy.rows = spliced(copy.rows, index, count, children);
            else if constexpr (std::is_same_v<Node, Row>)
                copy.cells = spliced(copy.cells, index, count, children);
            return TreeNode(std::make_shared<const Node>(std::move(copy)));
        },
        parent.levels.front().node);
    replaceNode(document, parent, std::move(changed));
}

// --- Checks

Error invalid(BlockId block, std::string message) {
    return {ErrorCode::InvalidArgument, std::move(message), "block " + std::to_string(block.value)};
}

bool isNull(const InlineObject& object) {
    return std::visit([](const auto& held) { return !held; }, object);
}

Result<void> checkRuns(const std::vector<Run>& runs, std::u16string_view text, BlockId block) {
    std::uint32_t end = 0;
    for (const Run& run : runs) {
        if (run.end <= end || run.end > text.size())
            return invalid(block, "a run is empty, out of order or too long");
        if (insideSurrogatePair(text, run.end))
            return invalid(block, "a run splits a surrogate pair");
        if (!run.props)
            return invalid(block, "a run has no properties");
        end = run.end;
    }
    if (end != text.size())
        return invalid(block, "the runs do not cover the text");
    return {};
}

Result<void> checkContent(std::u16string_view text, const std::vector<Run>& runs,
                          const std::vector<InlineObject>& objects, BlockId block) {
    if (static_cast<std::size_t>(std::ranges::count(text, objectCharacter)) != objects.size())
        return invalid(block, "the number of objects differs from the number of object characters");
    if (std::ranges::any_of(objects, isNull))
        return invalid(block, "an object is missing");
    return checkRuns(runs, text, block);
}

Result<void> checkAttrs(const ParagraphAttrs& attrs, BlockId block) {
    if (!attrs.props || !attrs.mark.props)
        return invalid(block, "the paragraph's or its mark's properties are missing");
    return {};
}

std::u16string legalContent(std::u16string_view text) {
    std::u16string result = legalText(text);
    for (std::size_t i = 0; i < text.size(); ++i)
        if (text[i] == objectCharacter)
            result[i] = objectCharacter;
    return result;
}

ParagraphAttrs attrsOf(const Paragraph& paragraph) {
    // Names every member, so that a new one, which steps would lose, does not compile here.
    const auto& [id, text, runs, objects, props, propsChange, mark] = paragraph;
    return {props, propsChange, mark};
}

void setAttrs(Paragraph& paragraph, const ParagraphAttrs& attrs) {
    const auto& [props, propsChange, mark] = attrs; // every member, as above
    paragraph.props = props;
    paragraph.propsChange = propsChange;
    paragraph.mark = mark;
}

} // namespace de
