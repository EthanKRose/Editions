#include "layout/leaves.h"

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
        const bool hasFields = std::ranges::any_of(node->objects, [](const InlineObject& object) {
            return std::holds_alternative<Ref<Field>>(object);
        });
        leaves_.all.push_back({&node, nullptr, place, leaves_.sections.size(), hasFields});
        if (node->mark.sectionBreak)
            leaves_.sections.push_back(node->mark.sectionBreak);
    }
    void addNode(const Ref<OpaqueBlock>& node, const TablePlace& place) {
        leaves_.all.push_back({nullptr, node.get(), place, leaves_.sections.size(), false});
    }
    void addNode(const Ref<FieldBlock>& node, const TablePlace& place) { add(node->children, place); }
    void addNode(const Ref<Wrapper>& node, const TablePlace& place) { add(node->children, place); }
    void addNode(const Ref<Table>& node, const TablePlace& /*around*/) {
        TablePlace place{node->props, 0, static_cast<std::uint32_t>(node->rows.size()), 0, 1};
        for (const Ref<Row>& row : node->rows) {
            place.column = 0;
            place.columns = static_cast<std::uint32_t>(row->cells.size());
            for (const Ref<Cell>& cell : row->cells) {
                add(cell->children, place);
                ++place.column;
            }
            ++place.row;
        }
    }

    Leaves& leaves_;
};

} // namespace

Leaves::Leaves(const Document& document) {
    Collector(*this).add(document.stories->body()->blocks, {});
    sections.push_back(document.finalSection);
}

} // namespace de
