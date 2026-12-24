#pragma once

#include "core/base/result.h"
#include "core/edit/step.h"
#include "core/model/block_list.h"
#include "core/model/document.h"
#include "core/model/ids.h"
#include "core/model/inline.h"
#include "core/model/nodes.h"
#include "core/model/walk.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>
#include <vector>

namespace de {

// Internal to src/core, shared by the steps and the commands: finding a node by its ID, rebuilding the tree
// above a change, and the checks that more than one step needs.

// Everything that has a block ID.
using TreeNode = std::variant<Ref<Paragraph>, Ref<Table>, Ref<FieldBlock>, Ref<Wrapper>, Ref<OpaqueBlock>,
                              Ref<Row>, Ref<Cell>>;

// Nodes that hold a list of blocks, and nodes that hold nothing with an ID.
template <class Node>
inline constexpr bool holdsBlocks =
    std::is_same_v<Node, Cell> || std::is_same_v<Node, Wrapper> || std::is_same_v<Node, FieldBlock>;
template <class Node>
inline constexpr bool isLeaf = std::is_same_v<Node, Paragraph> || std::is_same_v<Node, OpaqueBlock>;

// The blocks, rows or cells of a node that is not a leaf.
template <class Node> const auto& childrenOf(const Node& node) {
    if constexpr (holdsBlocks<Node>)
        return node.children;
    else if constexpr (std::is_same_v<Node, Table>)
        return node.rows;
    else
        return node.cells;
}

// The way from a node up to its story. Shares the nodes.
struct BlockPath {
    struct Level {
        TreeNode node;
        std::size_t index = 0; // among the blocks, rows or cells of its parent
    };
    std::vector<Level> levels; // the node itself, its parent, and so on; empty: the story itself
    Ref<Story> story;

    // The list that holds the node. Null for a row, a cell or a story. Valid as long as this path.
    const BlockList* siblings() const;
    // The way from the parent up. Only for a node, not for a story.
    BlockPath parent() const { return {{levels.begin() + 1, levels.end()}, story}; }
};

// The node with this ID in any story of a valid document, or nothing. It walks the tree: most cheaply for
// blocks that are not nested, and all of it if there is no such node. In a long list it looks first near the
// place where the last search ended, so searches in the order of the document are cheap wherever they are.
std::optional<BlockPath> findNode(const Document& document, BlockId id);

// Puts a changed version, of the same kind, in the place of the node at `path`, which was found in this
// document. All nodes that are not above it stay shared.
void replaceNode(Document& document, const BlockPath& path, TreeNode changed);

// Puts `children` in the place of `count` ones from `index` on. The range lies in the parent, which was
// found in this document and is not a leaf, and the children are of the kind it holds, or none.
void replaceChildren(Document& document, const BlockPath& parent, std::size_t index, std::size_t count,
                     const Children& children);

// Puts a story in the place of the one with this ID, if there is one. Null removes that.
void replaceStory(Document& document, StoryId id, const Ref<Story>& story);

Error invalid(BlockId block, std::string message);

bool isNull(const InlineObject& object);
// Whether the runs cover the text, in order, none empty or ending inside a surrogate pair, and with
// properties.
Result<void> checkRuns(const std::vector<Run>& runs, std::u16string_view text, BlockId block);
// The same, and whether there is an object for each object character.
Result<void> checkContent(std::u16string_view text, const std::vector<Run>& runs,
                          const std::vector<InlineObject>& objects, BlockId block);
Result<void> checkAttrs(const ParagraphAttrs& attrs, BlockId block);

// legalText() for text whose object characters have an object.
std::u16string legalContent(std::u16string_view text);

// Appends runs that count from the end of `runs`, merging neighbours that are equal (SPEC 4.3, rule 2).
void appendRuns(std::vector<Run>& runs, const std::vector<Run>& added);
// [from, to) of a paragraph's content, with the very runs and objects it has.
InlineSlice sliceOf(const Paragraph& paragraph, std::uint32_t from, std::uint32_t to);

ParagraphAttrs attrsOf(const Paragraph& paragraph);
void setAttrs(Paragraph& paragraph, const ParagraphAttrs& attrs);

// Calls visit(id, paragraph or nullptr) for the children and all in them, like walk().
template <class Visit> void walkChildren(const Children& children, const Visit& visit) {
    std::visit(
        [&visit](const auto& nodes) {
            for (const auto& node : nodes) {
                if constexpr (std::is_same_v<std::remove_cvref_t<decltype(node)>, Block>)
                    walk(BlockList::Entry{blockId(node), node}, visit);
                else
                    walk(node, visit);
            }
        },
        children);
}

// Applies any step without moving anchors. On an error, or if memory runs out, `working` is unchanged.
Result<Applied> applyToTree(Document& working, const Step& step);

// The steps in apply_blocks.cpp and anchors.cpp, for applyToTree().
Result<Applied> apply(Document& working, const SetBlockAttrs& step);
Result<Applied> apply(Document& working, const ReplaceChildren& step);
Result<Applied> apply(Document& working, const SetPart& step);
Result<Applied> apply(Document& working, const SetAnchor& step);
Result<Applied> applyAnchors(Document& working, const Ref<AnchorTable>& table);

} // namespace de
