#pragma once

#include "core/model/block_list.h"
#include "core/model/ids.h"
#include "core/model/nodes.h"

#include <type_traits>
#include <variant>

namespace de {

// Internal to src/core. Calls visit(id, paragraph or nullptr) for every block, row and cell in reading
// order, a parent before its children. Skips null pointers. Reads IDs of paragraphs from the list, so it does
// not touch the paragraphs themselves. Recurses with the nesting of blocks, which importers and commands cap
// (SPEC 5.5, 8.6).
template <class Visit> void walk(const BlockList& blocks, const Visit& visit);

template <class Visit> void walk(const Ref<Cell>& cell, const Visit& visit) {
    if (!cell)
        return;
    visit(cell->id, nullptr);
    walk(cell->children, visit);
}

template <class Visit> void walk(const Ref<Row>& row, const Visit& visit) {
    if (!row)
        return;
    visit(row->id, nullptr);
    for (const Ref<Cell>& cell : row->cells)
        walk(cell, visit);
}

template <class Visit> void walk(const BlockList::Entry& entry, const Visit& visit) {
    std::visit(
        [&](const auto& node) {
            using Node = typename std::decay_t<decltype(node)>::element_type;
            if (!node)
                return;
            if constexpr (std::is_same_v<Node, const Paragraph>) {
                visit(entry.id, node.get());
            } else {
                visit(entry.id, nullptr);
                if constexpr (std::is_same_v<Node, const Table>) {
                    for (const Ref<Row>& row : node->rows)
                        walk(row, visit);
                } else if constexpr (!std::is_same_v<Node, const OpaqueBlock>) {
                    walk(node->children, visit);
                }
            }
        },
        entry.block);
}

template <class Visit> void walk(const BlockList& blocks, const Visit& visit) {
    for (const Ref<BlockList::Chunk>& chunk : blocks.chunks())
        for (const BlockList::Entry& entry : *chunk)
            walk(entry, visit);
}

} // namespace de
