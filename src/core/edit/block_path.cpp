#include "core/edit/block_path.h"

#include <algorithm>
#include <memory>
#include <type_traits>
#include <utility>

namespace de {

namespace {

using Levels = std::vector<BlockPath::Level>;

template <class Node>
constexpr bool hasChildren =
    std::is_same_v<Node, Cell> || std::is_same_v<Node, Wrapper> || std::is_same_v<Node, FieldBlock>;

// Each search fills `levels` from the node found outwards. They recurse with the nesting of blocks, which
// importers and commands cap (SPEC 5.5, 8.6).
bool findIn(const BlockList& list, BlockId id, Levels& levels);

template <class Node> bool findAt(const std::vector<Ref<Node>>& nodes, BlockId id, Levels& levels);

// MSVC calls a parameter unused if only discarded branches read it.
template <class Node>
bool findInside([[maybe_unused]] const Ref<Node>& node, [[maybe_unused]] BlockId id,
                [[maybe_unused]] Levels& levels) {
    if constexpr (hasChildren<Node>)
        return findIn(node->children, id, levels);
    else if constexpr (std::is_same_v<Node, Table>)
        return findAt(node->rows, id, levels);
    else if constexpr (std::is_same_v<Node, Row>)
        return findAt(node->cells, id, levels);
    else
        return false;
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

bool findIn(const BlockList& list, BlockId id, Levels& levels) {
    // First the IDs of the list itself: they are contiguous, so this reads no node.
    if (const Block* found = list.find(id)) {
        levels.push_back(
            {std::visit([](const auto& node) { return TreeNode(node); }, *found), list.indexOf(id)});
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
        if (found)
            return true;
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

} // namespace

const BlockList* BlockPath::siblings() const {
    if (levels.size() == 1)
        return &story->blocks;
    return std::visit(
        []([[maybe_unused]] const auto& parent) -> const BlockList* {
            if constexpr (hasChildren<std::remove_cvref_t<decltype(*parent)>>)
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

void replaceBlocks(Document& document, const BlockPath& path, std::size_t count,
                   std::span<const Block> blocks) {
    const BlockList list = path.siblings()->splice(path.levels.front().index, count, blocks);
    TreeNode changed; // the new version of the level below
    for (std::size_t i = 1; i < path.levels.size(); ++i) {
        const std::size_t index = path.levels[i - 1].index;
        changed = std::visit(
            [&](const auto& old) {
                auto copy = *old;
                using Node = decltype(copy);
                if constexpr (hasChildren<Node>)
                    copy.children = i == 1 ? list : copy.children.replace(index, blockOf(changed));
                else if constexpr (std::is_same_v<Node, Table>)
                    copy.rows[index] = std::get<Ref<Row>>(changed);
                else if constexpr (std::is_same_v<Node, Row>)
                    copy.cells[index] = std::get<Ref<Cell>>(changed);
                return TreeNode(std::make_shared<const Node>(std::move(copy)));
            },
            path.levels[i].node);
    }

    Story copy = *path.story;
    copy.blocks =
        path.levels.size() == 1 ? list : copy.blocks.replace(path.levels.back().index, blockOf(changed));
    const Ref<Story> story = std::make_shared<const Story>(std::move(copy));
    std::vector<Ref<Story>> stories(document.stories->all().begin(), document.stories->all().end());
    std::ranges::replace(stories, path.story, story);
    document.stories = std::make_shared<const StoryMap>(std::move(stories));
}

} // namespace de
