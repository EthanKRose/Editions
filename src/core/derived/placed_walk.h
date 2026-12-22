#pragma once

#include "core/model/block_list.h"
#include "core/model/nodes.h"
#include "core/style/resolver.h"

#include <cstdint>
#include <type_traits>
#include <variant>

namespace de {

// Internal to src/core: calls visit(paragraph, its place in the innermost table) for all paragraphs in
// reading order, but goes only into the rows, cells and contents lists for which enter(node) holds. Skips
// null pointers. Recurses with the nesting of blocks, which importers and commands cap (SPEC 5.5, 8.6).
template <class Visit, class Enter>
void walkPlaced(const BlockList& blocks, const TablePlace& place, const Visit& visit, const Enter& enter);

template <class Visit, class Enter>
void walkPlaced(const Table& table, const Visit& visit, const Enter& enter) {
    TablePlace place{table.props, 0, static_cast<std::uint32_t>(table.rows.size()), 0, 1};
    for (const Ref<Row>& row : table.rows) {
        if (row && enter(*row)) {
            place.column = 0;
            place.columns = static_cast<std::uint32_t>(row->cells.size());
            for (const Ref<Cell>& cell : row->cells) {
                if (cell && enter(*cell))
                    walkPlaced(cell->children, place, visit, enter);
                ++place.column;
            }
        }
        ++place.row;
    }
}

template <class Visit, class Enter>
void walkPlaced(const BlockList& blocks, const TablePlace& place, const Visit& visit, const Enter& enter) {
    for (const Block& block : blocks)
        std::visit(
            [&]([[maybe_unused]] const auto& node) {
                using Node = typename std::decay_t<decltype(node)>::element_type;
                if (!node)
                    return;
                if constexpr (std::is_same_v<Node, const Paragraph>) {
                    visit(*node, place);
                } else if constexpr (std::is_same_v<Node, const Table>) {
                    walkPlaced(*node, visit, enter);
                } else if constexpr (std::is_same_v<Node, const FieldBlock>) {
                    if (enter(*node))
                        walkPlaced(node->children, place, visit, enter);
                } else if constexpr (std::is_same_v<Node, const Wrapper>) {
                    walkPlaced(node->children, place, visit, enter);
                }
            },
            block);
}

} // namespace de
