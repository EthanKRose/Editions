#include "core/commands/draft.h"
#include "core/edit/block_path.h"

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace de {

namespace {

using Changed = std::map<BlockId, Ref<Paragraph>>;

// Puts the changed paragraphs into nodes, which stay the very same without one, and takes them out of the
// map. Recurses with the nesting of blocks, which importers and commands cap (SPEC 5.5, 8.6).
template <class Node> Ref<Node> replaced(const Ref<Node>& node, Changed& changed) {
    if (changed.empty())
        return node;
    if constexpr (std::is_same_v<Node, Paragraph>) {
        const auto found = changed.find(node->id);
        return found == changed.end() ? node : changed.extract(found).mapped();
    } else if constexpr (std::is_same_v<Node, OpaqueBlock>) {
        return node;
    } else if constexpr (holdsBlocks<Node>) {
        std::optional<BlockList> children = withParagraphs(node->children, changed);
        if (!children)
            return node;
        Node result = *node;
        result.children = *std::move(children);
        return std::make_shared<const Node>(std::move(result));
    } else {
        auto children = childrenOf(*node);
        for (auto& child : children)
            child = replaced(child, changed);
        if (children == childrenOf(*node))
            return node;
        Node result = *node;
        if constexpr (std::is_same_v<Node, Table>)
            result.rows = std::move(children);
        else
            result.cells = std::move(children);
        return std::make_shared<const Node>(std::move(result));
    }
}

} // namespace

std::optional<BlockList> withParagraphs(const BlockList& blocks, Changed& changed) {
    std::vector<Block> children;
    bool isChanged = false;
    for (const Block& block : blocks) {
        children.push_back(
            std::visit([&changed](const auto& child) { return Block(replaced(child, changed)); }, block));
        isChanged = isChanged || !sameNode(children.back(), block);
    }
    return isChanged ? std::optional(BlockList(children)) : std::nullopt;
}

namespace {

void replaceIn(Draft& draft, const BlockList& blocks, Changed& changed) {
    for (const Block& block : blocks) {
        if (changed.empty())
            return;
        if (const auto* table = std::get_if<Ref<Table>>(&block))
            replaceChanged(draft, (*table)->id, 0, (*table)->rows, replaced(*table, changed)->rows,
                           std::equal_to<>());
        else if (const auto* wrapper = std::get_if<Ref<Wrapper>>(&block))
            replaceIn(draft, (*wrapper)->children, changed);
        else if (const auto* field = std::get_if<Ref<FieldBlock>>(&block))
            replaceIn(draft, (*field)->children, changed);
    }
}

} // namespace

std::set<BlockId> blocksWithPlaces(const Draft& draft) {
    std::set<BlockId> result{draft.caret().block};
    for (const Anchor& anchor : draft.document().anchors->anchors())
        result.insert({anchor.start.block, anchor.end.block});
    return result;
}

void replaceInTables(Draft& draft, const Story& story, Changed& changed) {
    if (changed.empty())
        return;
    Changed waiting; // where the step would not know how a place moves
    for (const BlockId id : blocksWithPlaces(draft)) {
        const auto found = changed.find(id);
        const Ref<Paragraph> old = found == changed.end() ? nullptr : findParagraph(draft.document(), id);
        if (old && old->text.size() != found->second->text.size())
            waiting.insert(changed.extract(found));
    }
    replaceIn(draft, story.blocks, changed);
    changed.merge(waiting);
}

void formatInTable(std::vector<Step>& steps, const Ref<Table>& table, Changed& changed) {
    if (auto step =
            stepForChanged(table->id, 0, table->rows, replaced(table, changed)->rows, std::equal_to<>()))
        steps.emplace_back(*std::move(step));
}

} // namespace de
