#include "core/commands/change_scope.h"

#include "core/commands/draft.h"
#include "core/edit/block_path.h"
#include "core/model/walk.h"

#include <cstddef>
#include <type_traits>
#include <variant>

// All functions here recurse with the nesting of blocks and fields, which importers and commands cap
// (SPEC 5.5, 8.6).

namespace de {

// How far the range covers a node.
struct ChangeScope::Reach {
    bool isAny = false, isAll = true;
    Part* last = nullptr; // of the last paragraph in both

    void add(const Reach& other) {
        last = other.last ? other.last : last;
        isAny = isAny || other.isAny;
        isAll = isAll && other.isAll;
    }
};

ChangeScope::Reach ChangeScope::reachOf(const BlockList& blocks) {
    Reach result;
    for (const Block& block : blocks)
        result.add(std::visit([this](const auto& node) { return this->reachOf(*node); }, block));
    return result;
}

ChangeScope::Reach ChangeScope::reachOf(const Paragraph& paragraph) {
    const auto found = parts_.find(paragraph.id);
    if (found == parts_.end())
        return {false, false};
    Part& part = found->second;
    return {true, part.from == 0 && part.to >= paragraph.text.size(), &part};
}

template <class Node> ChangeScope::Reach ChangeScope::reachOf(const Node& node) {
    Reach result;
    if constexpr (holdsBlocks<Node>) {
        result = reachOf(node.children);
    } else if constexpr (!isLeaf<Node>) {
        for (const auto& child : childrenOf(node))
            result.add(reachOf(*child));
    }
    if (result.isAny)
        touched_.insert(node.id);
    if (result.isAny && result.isAll) {
        covered_.insert(node.id);
        if constexpr (std::is_same_v<Node, Cell>) {
            // No selection reaches over the last end in a cell without going on behind it, and none touches a
            // nested table without text.
            result.last->isEnd = true;
            walk(node.children, [this](BlockId id, const Paragraph* paragraph) {
                if (!paragraph) {
                    touched_.insert(id);
                    covered_.insert(id);
                }
            });
        }
    }
    return result;
}

std::optional<ChangeScope> ChangeScope::of(const Document& document, const RevisionFilter& filter,
                                           Resolution resolution) {
    ChangeScope result(resolution);
    result.filter_ = filter;
    if (filter.range) {
        const std::optional<Range> range = rangeBetween(document, filter.range->from, filter.range->to);
        const std::optional<BlockPath> path = range ? findNode(document, range->from.block) : std::nullopt;
        if (!path)
            return {};
        const auto& [from, to] = *range;
        const bool isStoryEnd = !placeAfter(document, to.block);
        result.hasFinalSection_ = isStoryEnd && path->story->kind == StoryKind::Body;
        for (const Paragraph* paragraph : paragraphsIn(document, *range)) {
            const auto length = static_cast<std::uint32_t>(paragraph->text.size());
            const bool isFirst = paragraph->id == from.block;
            const bool isLast = paragraph->id == to.block;
            const bool isEnd = !isLast || (to.offset == length && isStoryEnd);
            result.parts_.emplace(paragraph->id,
                                  Part{isFirst ? from.offset : 0, isLast ? to.offset : length, isEnd, true});
        }
        result.reachOf(path->story->blocks);
    }
    if (!filter.range && !filter.author && !filter.kind)
        return result; // what goes together is meant together
    // What one round finds can only bring in what the next two find: a record its paragraph end, that the
    // halves of its move, and these their records.
    for (std::size_t known = 0;;) {
        for (const Ref<Story>& story : document.stories->all())
            result.collect(story->blocks);
        const std::size_t now = result.moves_.size() + result.ends_.size() + result.records_.size();
        if (now == known)
            return result;
        known = now;
    }
}

ChangeScope::Part ChangeScope::partOf(BlockId paragraph) const {
    if (!filter_.range)
        return {};
    const auto found = parts_.find(paragraph);
    return found == parts_.end() ? Part{0, 0, false, false} : found->second;
}

bool ChangeScope::takesRecord(const Ref<RevisionInfo>& info, bool isInRange) const {
    return isInRange && filter_.kind.value_or(RevisionKind::Formatting) == RevisionKind::Formatting &&
           (!filter_.author || *filter_.author == info->author);
}

ChangeScope::Taken ChangeScope::taken(const Ref<RevisionMarks>& marks, bool isInRange) const {
    if (!marks)
        return {};
    const auto takes = [&](const std::optional<ChangeMark>& mark, RevisionKind kind) {
        if (!mark)
            return false;
        return (mark->move && moves_.contains(*mark->move)) ||
               (isInRange && filter_.kind.value_or(kind) == kind &&
                (!filter_.author || *filter_.author == mark->info->author));
    };
    return {takes(marks->inserted, RevisionKind::Insertion), takes(marks->deleted, RevisionKind::Deletion),
            marks->formatted && takesRecord(marks->formatted->info, isInRange)};
}

bool ChangeScope::isLinked(const Paragraph& paragraph, const Ref<RevisionInfo>& info) const {
    const auto found = records_.find(paragraph.id);
    return found != records_.end() && found->second == info;
}

ChangeScope::Taken ChangeScope::takenAtEnd(const Paragraph& paragraph) const {
    const Ref<RevisionMarks>& marks = paragraph.mark.marks;
    Taken result = taken(marks, partOf(paragraph.id).isEnd);
    result.inserted = result.inserted || ends_.contains(paragraph.id);
    result.formatted =
        result.formatted || (marks && marks->formatted && isLinked(paragraph, marks->formatted->info));
    return result;
}

bool ChangeScope::takesRecord(const Paragraph& paragraph) const {
    const auto& record = paragraph.propsChange;
    return record &&
           (takesRecord(record->info, partOf(paragraph.id).isTouched) || isLinked(paragraph, record->info));
}

void ChangeScope::collect(const Ref<RevisionMarks>& marks, const Taken& taken) {
    if (taken.inserted && marks->inserted && marks->inserted->move)
        moves_.insert(*marks->inserted->move);
    if (taken.deleted && marks->deleted && marks->deleted->move)
        moves_.insert(*marks->deleted->move);
}

void ChangeScope::collect(const BlockList& blocks) {
    const Paragraph* previous = nullptr;
    for (const Block& block : blocks) {
        const auto* held = std::get_if<Ref<Paragraph>>(&block);
        if (!held) {
            previous = nullptr;
            std::visit(
                [this]([[maybe_unused]] const auto& node) {
                    using Node = std::remove_cvref_t<decltype(*node)>;
                    if constexpr (std::is_same_v<Node, Table>) {
                        for (const Ref<Row>& row : node->rows) {
                            collect(row->marks, taken(row->marks, covers(row->id)));
                            for (const Ref<Cell>& cell : row->cells) {
                                collect(cell->marks, taken(cell->marks, covers(cell->id)));
                                collect(cell->children);
                            }
                        }
                    } else if constexpr (holdsBlocks<Node>) {
                        collect(node->children);
                    }
                },
                block);
            continue;
        }
        const Paragraph& paragraph = **held;
        const Part part = partOf(paragraph.id);
        std::uint32_t begin = 0;
        for (const Run& run : paragraph.runs) {
            collect(run.marks, taken(run.marks, part.from < run.end && part.to > begin));
            begin = run.end;
        }
        const Ref<RevisionMarks>& marks = paragraph.mark.marks;
        const Taken end = takenAtEnd(paragraph);
        collect(marks, end);
        // Enter gave the end that it inserted and what it changed behind that the same RevisionInfo.
        if (previous && previous->mark.marks && previous->mark.marks->inserted) {
            const Ref<RevisionInfo>& info = previous->mark.marks->inserted->info;
            const bool isProps = paragraph.propsChange && paragraph.propsChange->info == info;
            const bool isLook = marks && marks->formatted && marks->formatted->info == info;
            if ((isProps || isLook) && (takenAtEnd(*previous).inserted ||
                                        (isProps && takesRecord(paragraph)) || (isLook && end.formatted))) {
                ends_.insert(previous->id);
                records_.emplace(paragraph.id, info);
            }
        }
        previous = &paragraph;
    }
}

} // namespace de
