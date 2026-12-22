#include "core/edit/block_path.h"
#include "core/edit/mapping.h"
#include "core/edit/step.h"
#include "core/model/walk.h"
#include "core/text/legal_text.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace de {

namespace {

Error invalid(StoryId story, std::string message) {
    return {ErrorCode::InvalidArgument, std::move(message), "story " + std::to_string(story.value)};
}

// --- Attributes. As with paragraphs, attrsOf() names every member of a node and setAttrs() every attribute,
// so that a new one does not compile until both know it.

TableAttrs attrsOf(const Table& table) {
    const auto& [id, props, grid, rows, propsChange] = table;
    return {props, propsChange, grid};
}
RowAttrs attrsOf(const Row& row) {
    const auto& [id, props, cells, marks, propsChange, shells] = row;
    return {props, marks, propsChange, shells};
}
CellAttrs attrsOf(const Cell& cell) {
    const auto& [id, props, children, marks, propsChange, shells] = cell;
    return {props, marks, propsChange, shells};
}
WrapperAttrs attrsOf(const Wrapper& wrapper) {
    const auto& [id, shell, children] = wrapper;
    return {shell};
}
FieldBlockAttrs attrsOf(const FieldBlock& block) {
    const auto& [id, field, children] = block;
    return {field};
}

void setAttrs(Table& table, const TableAttrs& attrs) {
    const auto& [props, propsChange, grid] = attrs;
    table.props = props;
    table.propsChange = propsChange;
    table.grid = grid;
}
void setAttrs(Row& row, const RowAttrs& attrs) {
    const auto& [props, marks, propsChange, shells] = attrs;
    row.props = props;
    row.marks = marks;
    row.propsChange = propsChange;
    row.shells = shells;
}
void setAttrs(Cell& cell, const CellAttrs& attrs) {
    const auto& [props, marks, propsChange, shells] = attrs;
    cell.props = props;
    cell.marks = marks;
    cell.propsChange = propsChange;
    cell.shells = shells;
}
void setAttrs(Wrapper& wrapper, const WrapperAttrs& attrs) {
    const auto& [shell] = attrs;
    wrapper.shell = shell;
}
void setAttrs(FieldBlock& block, const FieldBlockAttrs& attrs) {
    const auto& [field] = attrs;
    block.field = field;
}

Result<void> checkAttrs(const TableAttrs& attrs, BlockId block) {
    if (!attrs.props)
        return invalid(block, "the table's properties are missing");
    return {};
}
template <class Attrs> // of a row or a cell
    requires requires(const Attrs& attrs) { attrs.shells; }
Result<void> checkAttrs(const Attrs& attrs, BlockId block) {
    if (!attrs.props || std::ranges::find(attrs.shells, nullptr) != attrs.shells.end())
        return invalid(block, "the properties or a content control are missing");
    return {};
}
Result<void> checkAttrs(const WrapperAttrs& attrs, BlockId block) {
    if (!attrs.shell)
        return invalid(block, "the content control is missing");
    return {};
}
Result<void> checkAttrs(const FieldBlockAttrs& attrs, BlockId block) {
    if (!attrs.field)
        return invalid(block, "the field is missing");
    return {};
}

// --- What comes and goes

// All that the other blocks need to know about a node.
struct Trace {
    BlockId id;
    bool isParagraph = false;
    std::uint32_t length = 0; // of a paragraph's text
};
using Traces = std::vector<Trace>;

Traces sortedById(Traces traces) {
    std::ranges::sort(traces, {}, &Trace::id);
    return traces;
}

bool contains(const Traces& sorted, BlockId id) {
    return std::ranges::binary_search(sorted, id, {}, &Trace::id);
}

std::uint32_t lengthOf(const Paragraph& paragraph) {
    return static_cast<std::uint32_t>(paragraph.text.size());
}

// Adds nodes that are in the document.
template <class Nodes> void trace(const Nodes& nodes, Traces& traces) {
    walk(nodes, [&traces](BlockId id, const Paragraph* paragraph) {
        traces.push_back({id, paragraph != nullptr, paragraph ? lengthOf(*paragraph) : 0});
    });
}

// Adds a new node and all in it, or says what is wrong with it. Recurses with the nesting of blocks, which
// importers and commands cap (SPEC 5.5, 8.6).
template <class Node> Result<void> checkNew(const Ref<Node>& node, Traces& traces);

Result<void> checkNew(const Block& block, Traces& traces) {
    return std::visit([&traces](const auto& node) { return checkNew(node, traces); }, block);
}

template <class Nodes> Result<void> checkAllNew(const Nodes& nodes, Traces& traces) {
    for (const auto& node : nodes)
        if (const auto checked = checkNew(node, traces); !checked)
            return checked;
    return {};
}

template <class Node> Result<void> checkNew(const Ref<Node>& node, Traces& traces) {
    if (!node)
        return invalid(BlockId{}, "a new node is missing");
    if (node->id == BlockId{})
        return invalid(node->id, "a new node has no ID");
    if constexpr (std::is_same_v<Node, OpaqueBlock>) {
        if (!node->xml)
            return invalid(node->id, "the preserved XML is missing");
    } else {
        if (const auto checked = checkAttrs(attrsOf(*node), node->id); !checked)
            return checked;
    }
    if constexpr (std::is_same_v<Node, Paragraph>) {
        if (const auto checked = checkContent(node->text, node->runs, node->objects, node->id); !checked)
            return checked;
        if (!fitsParagraph(node->text.size(), 0) || legalContent(node->text) != node->text)
            return invalid(node->id, "a new paragraph's text is too long or not legal");
        traces.push_back({node->id, true, lengthOf(*node)});
        return {};
    } else {
        traces.push_back({node->id});
        if constexpr (holdsBlocks<Node>)
            if (node->children.empty())
                return invalid(node->id, "a new cell or container is empty");
        if constexpr (isLeaf<Node>)
            return {};
        else
            return checkAllNew(childrenOf(*node), traces);
    }
}

// Whether the new IDs are unique and none belongs to a node that stays. Both lists are sorted. Walks the
// document only if an ID is new.
Result<void> checkIds(const Document& working, const Traces& removed, const Traces& added) {
    const auto twin = std::ranges::adjacent_find(added, {}, &Trace::id);
    if (twin != added.end())
        return invalid(twin->id, "two new nodes have this ID");
    Traces fresh;
    std::ranges::set_difference(added, removed, std::back_inserter(fresh), {}, &Trace::id, &Trace::id);
    if (fresh.empty())
        return {};
    BlockId used;
    for (const Ref<Story>& story : working.stories->all()) {
        walk(story->blocks, [&](BlockId id, const Paragraph* /*paragraph*/) {
            if (contains(fresh, id))
                used = id;
        });
    }
    if (used != BlockId{})
        return invalid(used, "a new node's ID is already used");
    return {};
}

// The nodes that a step removes or adds.
struct Change {
    explicit Change(Traces nodes) : inOrder(std::move(nodes)), sorted(sortedById(inOrder)) {}

    Traces inOrder; // as read
    Traces sorted;

    // The one with the same ID that is a paragraph as well, or no paragraph as well.
    const Trace* find(const Trace& wanted) const {
        const auto found = std::ranges::lower_bound(sorted, wanted.id, {}, &Trace::id);
        return found != sorted.end() && found->id == wanted.id && found->isParagraph == wanted.isParagraph
                   ? &*found
                   : nullptr;
    }
};

// The nearest paragraphs around the changed nodes, which are the same before and after the step.
struct Surroundings {
    std::optional<Position> before, after;
};

// The nodes on one side that the other side does not have. Positions in them go to the end of the nearest
// paragraph before them, in the order of their own side, that both sides have, or else to the start of the
// nearest one after them (SPEC 5.2). If there is none, the start of the other side is all that is left.
Mapping::OneSided oneSided(const Change& side, const Change& other, const Surroundings& around) {
    Mapping::OneSided result;
    const auto isShared = [&other](const Trace& node) { return node.isParagraph && other.find(node); };
    std::optional<Position> fallback = around.before;
    if (!fallback) {
        const auto shared = std::ranges::find_if(side.inOrder, isShared);
        const auto first = std::ranges::find_if(other.inOrder, &Trace::isParagraph);
        if (shared != side.inOrder.end())
            fallback = Position{shared->id, 0};
        else if (around.after)
            fallback = around.after;
        else if (first != other.inOrder.end())
            fallback = Position{first->id, 0};
    }
    result.fallbacks.push_back(fallback.value_or(Position{}));
    bool isUsed = false; // whether a node has the last fallback
    for (const Trace& node : side.inOrder) {
        const Trace* partner = other.find(node);
        if (!partner) {
            result.blocks.push_back({node.id, static_cast<std::uint32_t>(result.fallbacks.size() - 1)});
            isUsed = true;
        } else if (partner->isParagraph) {
            if (isUsed)
                result.fallbacks.emplace_back();
            result.fallbacks.back() = {partner->id, partner->length};
            isUsed = false;
        }
    }
    std::ranges::sort(result.blocks, {}, &Mapping::OneSided::Entry::block);
    return result;
}

// A paragraph that is there before and after keeps its positions. An ID that changes its kind does not.
Mapping mappingOf(const Change& removed, const Change& added, const Surroundings& around,
                  std::optional<Position> named) {
    Mapping::OneSided gone = oneSided(removed, added, around);
    if (named)
        std::ranges::fill(gone.fallbacks, *named);
    std::vector<Mapping::Resized> resized;
    for (const Trace& old : removed.sorted)
        if (const Trace* now = added.find(old); now && now->length != old.length)
            resized.push_back({old.id, old.length, now->length});
    return Mapping::rebuilt(std::move(gone), oneSided(added, removed, around), std::move(resized));
}

// --- The nearest paragraph

enum class Side : std::uint8_t { First, Last };

const Paragraph* outermost(Side side, const Block& block);

// The first or last paragraph, in reading order, among the children [from, to) and in them, or nullptr.
template <class Nodes>
const Paragraph* outermost(Side side, const Nodes& nodes, std::size_t from, std::size_t to);

template <class Node> const Paragraph* outermost(Side side, const Ref<Node>& node) {
    if constexpr (std::is_same_v<Node, Paragraph>)
        return node.get();
    else if constexpr (isLeaf<Node>)
        return nullptr;
    else
        return outermost(side, childrenOf(*node), 0, childrenOf(*node).size());
}

const Paragraph* outermost(Side side, const Block& block) {
    return std::visit([side](const auto& node) { return outermost(side, node); }, block);
}

template <class Nodes>
const Paragraph* outermost(Side side, const Nodes& nodes, std::size_t from, std::size_t to) {
    for (; from < to; side == Side::First ? ++from : --to)
        if (const Paragraph* found = outermost(side, nodes.at(side == Side::First ? from : to - 1)))
            return found;
    return nullptr;
}

// Calls use(children) with the list of a parent that is not a leaf.
template <class Use> auto withChildren(const BlockPath& parent, const Use& use) {
    if (parent.levels.empty())
        return use(parent.story->blocks);
    return std::visit(
        [&use]([[maybe_unused]] const auto& node) {
            if constexpr (isLeaf<std::remove_cvref_t<decltype(*node)>>)
                return use(BlockList()); // never: findParent() returns no leaf
            else
                return use(childrenOf(*node));
        },
        parent.levels.front().node);
}

// The nearest paragraph in the story that ends before the child at `index`, or that starts from it on.
const Paragraph* nearest(Side side, BlockPath parent, std::size_t index) {
    while (true) {
        const Paragraph* found = withChildren(parent, [&](const auto& children) {
            return side == Side::Last ? outermost(side, children, 0, index)
                                      : outermost(side, children, index, children.size());
        });
        if (found || parent.levels.empty())
            return found;
        index = parent.levels.front().index + (side == Side::First ? 1 : 0);
        parent = parent.parent();
    }
}

// --- Parents and children

std::optional<BlockPath> findParent(const Document& document, const ParentId& id) {
    if (const auto* storyId = std::get_if<StoryId>(&id)) {
        const Ref<Story> story = document.stories->find(*storyId);
        return story ? std::optional(BlockPath{{}, story}) : std::nullopt;
    }
    std::optional<BlockPath> path = findNode(document, std::get<BlockId>(id));
    const bool isParent = path && std::visit(
                                      []([[maybe_unused]] const auto& node) {
                                          return !isLeaf<std::remove_cvref_t<decltype(*node)>>;
                                      },
                                      path->levels.front().node);
    return isParent ? path : std::nullopt;
}

Children take(const BlockPath& parent, std::size_t index, std::size_t count) {
    return withChildren(parent, [&](const auto& children) {
        const auto from = std::next(children.begin(), static_cast<std::ptrdiff_t>(index));
        const auto to = std::next(from, static_cast<std::ptrdiff_t>(count));
        return Children(std::vector(from, to));
    });
}

std::size_t sizeOf(const Children& children) {
    return std::visit([](const auto& nodes) { return nodes.size(); }, children);
}

// Whether the position is in a paragraph of this story.
bool exists(const Document& document, StoryId story, Position position) {
    const std::optional<BlockPath> path = findNode(document, position.block);
    if (!path || path->story->id != story)
        return false;
    const auto* paragraph = std::get_if<Ref<Paragraph>>(&path->levels.front().node);
    return paragraph && position.offset <= (*paragraph)->text.size() &&
           !insideSurrogatePair((*paragraph)->text, position.offset);
}

// --- Document parts

// Swaps one part, which the member pointer names, for a value that is not null.
template <class T>
Result<Applied> applyPart(Document& working, const SetPart& step, Ref<T> Document::* part) {
    const Ref<T>& value = std::get<Ref<T>>(step.value);
    if (!value)
        return invalid(BlockId{}, "the new document part is missing");
    Applied applied{step, SetPart{working.*part}, {}};
    working.*part = value;
    return applied;
}

Result<Applied> applyPart(Document& working, const SetPart& step, const SetStory& added) {
    if (!added.story)
        return invalid(StoryId{}, "the new story is missing");
    const Story& story = *added.story;
    if (story.id == StoryId{} || story.blocks.empty())
        return invalid(story.id, "the new story has no ID or no content");
    if ((story.id == working.stories->body()->id) != (story.kind == StoryKind::Body))
        return invalid(story.id, "the document would have no body or two");
    const Ref<Story> old = working.stories->find(story.id);
    Traces oldNodes;
    Traces newNodes;
    if (old)
        trace(old->blocks, oldNodes);
    if (const auto checked = checkAllNew(story.blocks, newNodes); !checked)
        return checked.error();
    const Change before(std::move(oldNodes));
    const Change after(std::move(newNodes));
    if (const auto checked = checkIds(working, before.sorted, after.sorted); !checked)
        return checked.error();

    Applied applied{step, old ? SetPart{SetStory{old}} : SetPart{RemoveStory{story.id}},
                    mappingOf(before, after, {}, {})};
    replaceStory(working, story.id, added.story);
    return applied;
}

Result<Applied> applyPart(Document& working, const SetPart& step, const RemoveStory& removed) {
    const Ref<Story> old = working.stories->find(removed.id);
    if (!old)
        return invalid(removed.id, "there is no such story");
    if (old->kind == StoryKind::Body)
        return invalid(removed.id, "the body cannot be removed");
    Traces nodes;
    trace(old->blocks, nodes);
    Applied applied{step, SetPart{SetStory{old}}, mappingOf(Change(std::move(nodes)), Change({}), {}, {})};
    replaceStory(working, removed.id, nullptr);
    return applied;
}

} // namespace

// --- The steps. Each checks everything before it changes `working`.

Result<Applied> apply(Document& working, const SetBlockAttrs& step) {
    const std::optional<BlockPath> path = findNode(working, step.block);
    if (!path)
        return invalid(step.block, "there is no such block");
    return std::visit(
        [&]([[maybe_unused]] const auto& node, [[maybe_unused]] const auto& attrs) -> Result<Applied> {
            using Node = std::remove_cvref_t<decltype(*node)>;
            if constexpr (requires(Node& changed) { setAttrs(changed, attrs); }) {
                if (const auto checked = checkAttrs(attrs, step.block); !checked)
                    return checked.error();
                Node changed = *node;
                setAttrs(changed, attrs);
                Applied applied{step, SetBlockAttrs{step.block, attrsOf(*node)}, {}};
                replaceNode(working, *path, Ref<Node>(std::make_shared<const Node>(std::move(changed))));
                return applied;
            } else {
                return invalid(step.block, "the attributes are for another kind of block");
            }
        },
        path->levels.front().node, step.attrs);
}

Result<Applied> apply(Document& working, const ReplaceChildren& step) {
    const auto rejected = [&step](std::string message) {
        return std::visit([&message](auto id) { return invalid(id, std::move(message)); }, step.parent);
    };
    const std::optional<BlockPath> parent = findParent(working, step.parent);
    if (!parent)
        return rejected("there is no such story or parent block");
    const std::size_t size = withChildren(*parent, [](const auto& children) { return children.size(); });
    if (step.index > size || step.count > size - step.index)
        return rejected("the range is not among the children");
    const Children old = take(*parent, step.index, step.count);
    const std::size_t added = sizeOf(step.newChildren);
    if (added > 0 && step.newChildren.index() != old.index())
        return rejected("the children do not fit the parent");
    if (added == 0 && step.count == size && std::holds_alternative<std::vector<Block>>(old))
        return rejected("the story, cell or container would be empty");

    Traces oldNodes;
    Traces newNodes;
    std::visit(
        [&oldNodes](const auto& nodes) {
            for (const auto& node : nodes) {
                if constexpr (std::is_same_v<std::remove_cvref_t<decltype(node)>, Block>)
                    trace(BlockList::Entry{blockId(node), node}, oldNodes);
                else
                    trace(node, oldNodes);
            }
        },
        old);
    const auto checkedNodes =
        std::visit([&newNodes](const auto& nodes) { return checkAllNew(nodes, newNodes); }, step.newChildren);
    if (!checkedNodes)
        return checkedNodes.error();
    const Change before(std::move(oldNodes));
    const Change after(std::move(newNodes));
    if (const auto checked = checkIds(working, before.sorted, after.sorted); !checked)
        return checked.error();

    Document changed = working;
    replaceChildren(changed, *parent, step.index, step.count, step.newChildren);
    if (step.fallback && !exists(changed, parent->story->id, *step.fallback))
        return invalid(step.fallback->block, "the fallback is not a place in the story after the step");

    const Paragraph* previous = nearest(Side::Last, *parent, step.index);
    const Paragraph* next = nearest(Side::First, *parent, step.index + step.count);
    const Surroundings around{previous ? std::optional(Position{previous->id, lengthOf(*previous)})
                                       : std::nullopt,
                              next ? std::optional(Position{next->id, 0}) : std::nullopt};
    Applied applied{step, ReplaceChildren{step.parent, step.index, added, old, {}},
                    mappingOf(before, after, around, step.fallback)};
    working = std::move(changed);
    return applied;
}

Result<Applied> apply(Document& working, const SetPart& step) {
    return std::visit(
        [&]([[maybe_unused]] const auto& value) {
            using Value = std::remove_cvref_t<decltype(value)>;
            if constexpr (std::is_same_v<Value, Ref<StyleSheet>>)
                return applyPart(working, step, &Document::styles);
            else if constexpr (std::is_same_v<Value, Ref<Numbering>>)
                return applyPart(working, step, &Document::numbering);
            else if constexpr (std::is_same_v<Value, Ref<DocSettings>>)
                return applyPart(working, step, &Document::settings);
            else if constexpr (std::is_same_v<Value, Ref<SectionProps>>)
                return applyPart(working, step, &Document::finalSection);
            else if constexpr (std::is_same_v<Value, Ref<CommentTable>>)
                return applyPart(working, step, &Document::comments);
            else
                return applyPart(working, step, value);
        },
        step.value);
}

} // namespace de
