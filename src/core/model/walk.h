#pragma once

#include "core/model/block_list.h"
#include "core/model/ids.h"
#include "core/model/nodes.h"

#include <cstddef>
#include <type_traits>
#include <variant>

namespace de {

// Internal to src/core. Calls visit(id, paragraph or nullptr) for every block, row and cell in reading
// order, a parent before its children. Skips null pointers. Reads IDs of paragraphs from the list, so it does
// not touch the paragraphs themselves. Recurses with the nesting of blocks, which importers and commands cap
// (SPEC 5.5, 8.6). A visitor with a third parameter also gets in how many cells, Wrappers and FieldBlocks
// the node is, counted from `depth`.
template <class Visit> void walk(const BlockList& blocks, const Visit& visit, std::size_t depth = 0);

template <class Visit>
void visitNode(const Visit& visit, BlockId id, const Paragraph* paragraph,
               [[maybe_unused]] std::size_t depth) {
    if constexpr (std::is_invocable_v<const Visit&, BlockId, const Paragraph*, std::size_t>)
        visit(id, paragraph, depth);
    else
        visit(id, paragraph);
}

template <class Visit> void walk(const Ref<Cell>& cell, const Visit& visit, std::size_t depth = 0) {
    if (!cell)
        return;
    visitNode(visit, cell->id, nullptr, depth);
    walk(cell->children, visit, depth + 1);
}

template <class Visit> void walk(const Ref<Row>& row, const Visit& visit, std::size_t depth = 0) {
    if (!row)
        return;
    visitNode(visit, row->id, nullptr, depth);
    for (const Ref<Cell>& cell : row->cells)
        walk(cell, visit, depth);
}

template <class Visit> void walk(const BlockList::Entry& entry, const Visit& visit, std::size_t depth = 0) {
    std::visit(
        [&](const auto& node) {
            using Node = typename std::decay_t<decltype(node)>::element_type;
            if (!node)
                return;
            if constexpr (std::is_same_v<Node, const Paragraph>) {
                visitNode(visit, entry.id, node.get(), depth);
            } else {
                visitNode(visit, entry.id, nullptr, depth);
                if constexpr (std::is_same_v<Node, const Table>) {
                    for (const Ref<Row>& row : node->rows)
                        walk(row, visit, depth);
                } else if constexpr (!std::is_same_v<Node, const OpaqueBlock>) {
                    walk(node->children, visit, depth + 1);
                }
            }
        },
        entry.block);
}

template <class Visit> void walk(const BlockList& blocks, const Visit& visit, std::size_t depth) {
    for (const Ref<BlockList::Chunk>& chunk : blocks.chunks())
        for (const BlockList::Entry& entry : *chunk)
            walk(entry, visit, depth);
}

} // namespace de
