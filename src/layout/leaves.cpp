#include "layout/leaves.h"

#include "core/commands/table_grid.h"

#include <algorithm>
#include <cstdint>
#include <variant>

namespace de {

namespace {

class Collector {
public:
    explicit Collector(Leaves& leaves) : leaves_(leaves) {}

    // Recurses with the nesting of blocks, which importers and commands cap (SPEC 5.5, 8.6).
    void add(const BlockList& blocks, const TablePlace& place) {
        for (const Block& block : blocks)
            std::visit([&](const auto& node) { addNode(node, place); }, block);
    }

private:
    void addNode(const Ref<Paragraph>& node, const TablePlace& place) {
        const auto has = [&node]<class Object>() {
            return std::ranges::any_of(node->objects, [](const InlineObject& object) {
                return std::holds_alternative<Ref<Object>>(object);
            });
        };
        leaves_.all.push_back({&node, nullptr, place, leaves_.sections.size(),
                               has.template operator()<Field>(), has.template operator()<NoteRef>(), cell_});
        if (node->mark.sectionBreak)
            leaves_.sections.push_back(node->mark.sectionBreak);
    }
    void addNode(const Ref<OpaqueBlock>& node, const TablePlace& place) {
        leaves_.all.push_back({nullptr, node.get(), place, leaves_.sections.size(), false, false, cell_});
    }
    void addNode(const Ref<FieldBlock>& node, const TablePlace& place) { add(node->children, place); }
    void addNode(const Ref<Wrapper>& node, const TablePlace& place) { add(node->children, place); }
    void addNode(const Ref<Table>& node, const TablePlace& around) {
        const bool isOutermost = !around.table;
        if (isOutermost)
            leaves_.tables.push_back({&node, leaves_.rows.size(), leaves_.all.size(), 0});
        TablePlace place{node->props, 0, static_cast<std::uint32_t>(node->rows.size()), 0, 1};
        for (const Ref<Row>& row : node->rows) {
            const std::size_t first = leaves_.all.size();
            place.column = 0;
            place.columns = static_cast<std::uint32_t>(row->cells.size());
            for (const Ref<Cell>& cell : row->cells) {
                if (isOutermost)
                    cell_ = place.column;
                add(cell->children, place);
                ++place.column;
            }
            if (isOutermost)
                leaves_.rows.push_back({leaves_.tables.size() - 1, first, leaves_.all.size()});
            ++place.row;
        }
        if (isOutermost)
            leaves_.tables.back().end = leaves_.all.size();
    }

    Leaves& leaves_;
    std::uint32_t cell_ = 0; // of the outermost table
};

} // namespace

Leaves::Leaves(const Document& document) {
    Collector(*this).add(document.stories->body()->blocks, {});
    sections.push_back(document.finalSection);
}

Leaves::Leaves(const Story& story, const Ref<SectionProps>& section) {
    Collector(*this).add(story.blocks, {});
    sections.assign(all.empty() ? 1 : all.back().section + 1, section);
}

const LeafRow* Leaves::rowOf(std::size_t leaf) const {
    const auto found = std::ranges::upper_bound(rows, leaf, {}, &LeafRow::end);
    return found != rows.end() && found->first <= leaf ? &*found : nullptr;
}

std::size_t Leaves::unitOf(std::size_t leaf) const {
    const LeafRow* row = rowOf(leaf);
    return row ? row->first : leaf;
}

std::size_t Leaves::lastUnitOf(std::size_t leaf) const {
    const LeafRow* row = rowOf(leaf);
    if (!row)
        return leaf;
    const LeafTable& table = tables[row->table];
    const std::vector<Ref<Row>>& nodes = (*table.table)->rows;
    const LeafRow* const first = &rows[table.firstRow];
    const auto index = static_cast<std::size_t>(row - first);
    const std::uint32_t cell = all[leaf].cell;
    if (index > 0 && continues(*nodes[index]->cells[cell]) &&
        std::ranges::binary_search(placesOf(*nodes[index - 1]), placesOf(*nodes[index])[cell]))
        return row->first;
    return first[mergedRows(nodes, index, cell).second - 1].first;
}

std::pair<std::size_t, std::size_t> Leaves::mergedUnitsOf(std::size_t leaf) const {
    const LeafRow* row = rowOf(leaf);
    if (!row)
        return {leaf, leaf};
    const LeafTable& table = tables[row->table];
    const std::vector<Ref<Row>>& nodes = (*table.table)->rows;
    const auto goesOn = [&nodes](std::size_t index) { // from the row before
        return index > 0 && index < nodes.size() &&
               std::ranges::any_of(
                   nodes[index]->cells, [](const Ref<Cell>& cell) { return continues(*cell); });
    };
    const LeafRow* const first = &rows[table.firstRow];
    auto from = static_cast<std::size_t>(row - first), to = from;
    while (goesOn(from))
        --from;
    while (goesOn(to + 1))
        ++to;
    return {first[from].first, first[to].first};
}

std::size_t leavesIn(const Row& row) {
    std::size_t result = 0;
    for (const Ref<Cell>& cell : row.cells)
        result += leavesIn(cell->children);
    return result;
}

std::size_t leavesIn(const BlockList& blocks) {
    std::size_t result = 0;
    for (const Block& block : blocks) {
        if (const auto* table = std::get_if<Ref<Table>>(&block)) {
            for (const Ref<Row>& row : (*table)->rows)
                result += leavesIn(*row);
        } else if (const auto* wrapper = std::get_if<Ref<Wrapper>>(&block)) {
            result += leavesIn((*wrapper)->children);
        } else if (const auto* field = std::get_if<Ref<FieldBlock>>(&block)) {
            result += leavesIn((*field)->children);
        } else {
            ++result;
        }
    }
    return result;
}

} // namespace de
