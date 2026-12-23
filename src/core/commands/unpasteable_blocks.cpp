#include "core/commands/draft.h"
#include "core/commands/slice_prepare.h"

#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace de {

namespace {

// See withoutUnpasteable().
class LeavingOut {
public:
    LeavingOut(bool isTracked, DropReport& dropped) : isTracked_(isTracked), dropped_(dropped) {}

    BlockList from(const BlockList& blocks) {
        List list;
        add(blocks, list);
        return BlockList(list.blocks);
    }

private:
    struct List {
        std::vector<Block> blocks;
        std::optional<BlockId> gap; // a block that stood behind the last one
    };

    void add(const BlockList& blocks, List& to) {
        for (const Block& block : blocks)
            std::visit([&](const auto& node) { add(node, to); }, block);
    }
    void add(const Ref<Paragraph>& paragraph, List& to) { put(paragraph, to); }
    void add(const Ref<OpaqueBlock>& block, List& to) {
        ++dropped_[Dropped::OpaqueContent];
        to.gap = block->id;
    }
    void add(const Ref<Wrapper>& wrapper, List& to) {
        ++dropped_[Dropped::ContentControl];
        add(wrapper->children, to);
    }
    void add(const Ref<FieldBlock>& field, List& to) {
        if (isTracked_) {
            ++dropped_[Dropped::Field];
            add(field->children, to);
            return;
        }
        FieldBlock result = *field;
        result.children = from(result.children);
        put(std::make_shared<const FieldBlock>(std::move(result)), to);
    }
    void add(const Ref<Table>& old, List& to) {
        if (isTracked_ && old->rows.empty()) {
            ++dropped_[Dropped::EmptyTable];
            to.gap = old->id;
            return;
        }
        Table table = *old;
        for (Ref<Row>& each : table.rows) {
            Row row = *each;
            for (Ref<Cell>& inner : row.cells) {
                Cell cell = *inner;
                cell.children = from(cell.children);
                inner = std::make_shared<const Cell>(std::move(cell));
            }
            each = std::make_shared<const Row>(std::move(row));
        }
        // Without a block between them two tables would become one in a file.
        if (to.gap && !to.blocks.empty() && std::holds_alternative<Ref<Table>>(to.blocks.back()))
            put(emptyWith(*to.gap), to);
        put(std::make_shared<const Table>(std::move(table)), to);
    }
    static void put(Block block, List& to) {
        to.blocks.push_back(std::move(block));
        to.gap.reset();
    }

    bool isTracked_;
    DropReport& dropped_;
};

} // namespace

BlockList withoutUnpasteable(const BlockList& blocks, bool isTracked, DropReport& dropped) {
    return LeavingOut(isTracked, dropped).from(blocks);
}

} // namespace de
