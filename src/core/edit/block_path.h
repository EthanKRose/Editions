#pragma once

#include "core/model/block_list.h"
#include "core/model/document.h"
#include "core/model/ids.h"
#include "core/model/nodes.h"

#include <cstddef>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace de {

// Internal to src/core/edit: finding a node by its ID and rebuilding the tree above a change.

// Everything that has a block ID.
using TreeNode = std::variant<Ref<Paragraph>, Ref<Table>, Ref<FieldBlock>, Ref<Wrapper>, Ref<OpaqueBlock>,
                              Ref<Row>, Ref<Cell>>;

// The way from a node up to its story. Shares the nodes.
struct BlockPath {
    struct Level {
        TreeNode node;
        std::size_t index = 0; // among the blocks, rows or cells of its parent
    };
    std::vector<Level> levels; // the node itself, its parent, and so on; never empty
    Ref<Story> story;

    // The list that holds the node. Null for a row or a cell. Valid as long as this path.
    const BlockList* siblings() const;
};

// The node with this ID in any story of a valid document, or nothing. It walks the tree: most cheaply for
// blocks that are not nested, and all of it if there is no such node.
std::optional<BlockPath> findNode(const Document& document, BlockId id);

// Puts `blocks` in the place of `count` blocks from the one at `path` on, which is not a row or a cell and
// was found in this document. All nodes that are not above it stay shared.
void replaceBlocks(Document& document, const BlockPath& path, std::size_t count,
                   std::span<const Block> blocks);

} // namespace de
