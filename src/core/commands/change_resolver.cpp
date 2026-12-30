#include "core/commands/change_resolver.h"

#include "core/commands/revisions.h"
#include "core/edit/block_path.h"
#include "core/edit/nearest_left.h"
#include "core/model/walk.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <ranges>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

// Resolving tracked changes in the order of SPEC 6.5: for each list of blocks from the last to the first, the
// text of a paragraph or the rows of a table, and then the paragraph's end. So what is behind an end is done
// when it is decided whether there is a paragraph to join with. The parts of a joined paragraph are only put
// together when all are known.
//
// All functions here recurse with the nesting of blocks and fields, which importers and commands cap
// (SPEC 5.5, 8.6).

namespace de {

namespace {

const Field* fieldIn(const InlineObject& object) {
    const auto* field = std::get_if<Ref<Field>>(&object);
    return field ? field->get() : nullptr;
}

bool isTracked(const std::vector<Run>& runs, const std::vector<InlineObject>& objects) {
    return std::ranges::any_of(runs, [](const Run& run) { return run.marks != nullptr; }) ||
           std::ranges::any_of(objects, [](const InlineObject& object) {
               const Field* field = fieldIn(object);
               return field && isTracked(field->cached.runs, field->cached.objects);
           });
}

bool holdsPair(const InlineObject& object, const std::set<PairId>& pairs) {
    PairCounts own;
    countPairs({object}, own);
    return std::ranges::any_of(own, [&pairs](const auto& pair) { return pairs.contains(pair.first); });
}

MarkerRoles rolesIn(const Document& document) {
    MarkerRoles result;
    for (const Ref<Story>& story : document.stories->all())
        addRoles(*story, result);
    return result;
}

bool startsWithParagraph(const Block& block) {
    if (const auto* wrapper = std::get_if<Ref<Wrapper>>(&block))
        return startsWithParagraph((*wrapper)->children.front());
    return std::holds_alternative<Ref<Paragraph>>(block) || std::holds_alternative<Ref<FieldBlock>>(block);
}

Ref<SectionProps> resolvedSection(const SectionProps& section, bool isReject) {
    SectionProps result = section;
    if (isReject) {
        result = *section.propsChange->old;
        // Which headers and footers there are is not tracked (SPEC 6.4).
        result.headerDefault = section.headerDefault;
        result.headerFirst = section.headerFirst;
        result.headerEven = section.headerEven;
        result.footerDefault = section.footerDefault;
        result.footerFirst = section.footerFirst;
        result.footerEven = section.footerEven;
    }
    result.propsChange = nullptr;
    return std::make_shared<const SectionProps>(std::move(result));
}

} // namespace

// --- Text

InlineSlice ChangeResolver::leftOf(const std::u16string& text, const std::vector<Piece>& pieces,
                                   const std::vector<InlineObject>& objects, std::vector<Gone>* gone) {
    InlineSlice result;
    std::uint32_t start = 0;
    std::uint32_t removed = 0;
    auto object = objects.begin();
    for (const auto& [run, isGoing] : pieces) {
        const std::u16string_view piece = std::u16string_view(text).substr(start, run.end - start);
        const auto next = object + std::ranges::count(piece, objectCharacter);
        if (!isGoing) {
            result.text += piece;
            result.objects.insert(result.objects.end(), object, next);
            Run left = run;
            left.end = run.end - start;
            appendRuns(result.runs, {left});
        } else {
            if (gone && !gone->empty() && gone->back().to == start)
                gone->back().to = run.end;
            else if (gone)
                gone->push_back({start, run.end, removed});
            removed += run.end - start;
        }
        object = next;
        start = run.end;
    }
    return result;
}

// Nothing points into the saved result of a field. Out of the range, only markers go from it.
InlineSlice ChangeResolver::savedResult(const InlineSlice& old, bool isInRange) const {
    std::vector<InlineObject> objects = old.objects;
    const ChangeScope::Part part = isInRange ? ChangeScope::Part{} : ChangeScope::Part{0, 0, false, false};
    const std::vector<Piece> pieces = piecesOf(old.text, old.runs, objects, part);
    return leftOf(old.text, pieces, objects, nullptr);
}

// The text cut where what happens to it changes. Also resolves the changes in saved results.
std::vector<ChangeResolver::Piece> ChangeResolver::piecesOf(const std::u16string& text,
                                                            const std::vector<Run>& runs,
                                                            std::vector<InlineObject>& objects,
                                                            const ChangeScope::Part& part) const {
    std::vector<std::uint32_t> broken; // the places of markers that go with others
    std::size_t index = 0;
    for (std::uint32_t i = 0; index < objects.size() && i < text.size(); ++i) {
        if (text[i] != objectCharacter)
            continue;
        InlineObject& object = objects[index++];
        const bool isInRange = i >= part.from && i < part.to;
        const bool isBroken = !broken_.empty() && holdsPair(object, broken_);
        const Field* field = fieldIn(object);
        if (isBroken && !field) {
            broken.push_back(i);
        } else if (field &&
                   (isBroken || (isInRange && isTracked(field->cached.runs, field->cached.objects)))) {
            Field changed = *field;
            changed.cached = savedResult(field->cached, isInRange);
            object = std::make_shared<const Field>(std::move(changed));
        }
    }

    std::vector<Piece> result;
    std::uint32_t begin = 0;
    auto lone = broken.begin();
    for (const Run& run : runs) {
        while (begin < run.end) {
            std::uint32_t end = run.end;
            for (const std::uint32_t edge : {part.from, part.to})
                if (begin < edge && edge < end)
                    end = edge;
            const bool isLone = lone != broken.end() && *lone == begin;
            if (isLone)
                end = *lone++ + 1;
            else if (lone != broken.end())
                end = std::min(end, *lone);
            Piece piece{run, isLone};
            const bool isInRange = begin >= part.from && end <= part.to;
            if (!isLone)
                piece.isGoing = resolveMarks(piece.run.marks, piece.run.props,
                                             scope_.taken(run.marks, isInRange), scope_.isReject());
            piece.run.end = begin = end;
            result.push_back(std::move(piece));
        }
    }
    return result;
}

Ref<Paragraph> ChangeResolver::withoutChanges(const Ref<Paragraph>& old, const RevisionInfo* linked,
                                              bool& isEndGoing) {
    isEndGoing = false;
    const ParagraphMark& oldMark = old->mark;
    if (!old->propsChange && !oldMark.marks && !(oldMark.sectionBreak && oldMark.sectionBreak->propsChange) &&
        !isTracked(old->runs, old->objects) && (broken_.empty() || old->objects.empty()))
        return old;

    Paragraph result = *old;
    const std::vector<Piece> pieces = piecesOf(old->text, old->runs, result.objects, scope_.partOf(old->id));
    std::vector<Gone> gone;
    InlineSlice left = leftOf(old->text, pieces, result.objects, &gone);
    result.text = std::move(left.text);
    result.runs = std::move(left.runs);
    result.objects = std::move(left.objects);
    if (!gone.empty())
        moved_[old->id] = {std::move(gone), {old->id, 0}};

    if (scope_.takesRecord(*old) && old->propsChange->info.get() != linked) {
        if (scope_.isReject())
            result.props = old->propsChange->old;
        result.propsChange = nullptr;
    }
    const Ref<SectionProps>& section = oldMark.sectionBreak;
    if (section && section->propsChange &&
        scope_.takesRecord(section->propsChange->info, scope_.partOf(old->id).isTouched))
        result.mark.sectionBreak = resolvedSection(*section, scope_.isReject());
    ChangeScope::Taken end = scope_.takenAtEnd(*old);
    if (end.formatted && oldMark.marks->formatted->info.get() == linked)
        end.formatted = false;
    isEndGoing = resolveMarks(result.mark.marks, result.mark.props, end, scope_.isReject());
    if (result == *old) // nothing in it is meant
        return old;
    return std::make_shared<const Paragraph>(std::move(result));
}

// --- Lists of blocks

// Puts a list together from its last block to its first.
class ChangeResolver::ListBuilder {
public:
    explicit ListBuilder(ChangeResolver& resolver) : resolver_(resolver) {}

    // Any block but a paragraph.
    void add(Block block) {
        finishParagraph();
        push(std::move(block));
    }
    // `mustStart`: the list has to start with a paragraph, and this is its first block.
    void add(const Ref<Paragraph>& paragraph, bool isEndGoing, bool mustStart) {
        if (isEndGoing && last_) {
            last_->attrs = joined(*paragraph, last_->attrs);
            last_->parts.push_back(paragraph);
            return;
        }
        if (isEndGoing && !result_.empty() && paragraph->text.empty() &&
            (!mustStart || startsWithParagraph(result_.back()))) {
            // What was at its start stays before what comes next once tables that may go again are gone.
            if (start_)
                resolver_.moved_[paragraph->id].start = *start_;
            (start_ ? resolver_.removed_ : resolver_.lost_).insert(paragraph->id);
            return;
        }
        finishParagraph();
        Joined alone{attrsOf(*paragraph), {paragraph}};
        if (Ref<RevisionMarks>& marks = alone.attrs.mark.marks; isEndGoing) { // there is nothing to join with
            const RevisionMarks left{{}, {}, marks->formatted};
            marks = left.formatted ? std::make_shared<const RevisionMarks>(left) : nullptr;
        }
        last_ = std::move(alone);
    }
    // From the first to the last.
    std::vector<Block> take() {
        finishParagraph();
        std::ranges::reverse(result_);
        return std::move(result_);
    }

private:
    // `next`: what is after the paragraph so far.
    ParagraphAttrs joined(const Paragraph& paragraph, const ParagraphAttrs& next) const {
        ParagraphAttrs result;
        const Ref<RevisionMarks>& marks = paragraph.mark.marks;
        if (resolver_.scope_.isReject() && marks && marks->inserted) {
            const Ref<RevisionInfo>& info = marks->inserted->info;
            result = attrsWithoutEnd(paragraph, info, next);
            if (result.propsChange && result.propsChange->info == info) { // part of what is rejected
                result.props = result.propsChange->old;
                result.propsChange = nullptr;
            }
        } else {
            result = isAllDeleted(paragraph) ? next : attrsOf(paragraph);
            result.mark = next.mark;
        }
        return result;
    }
    void finishParagraph() {
        const std::optional<Joined> last = std::exchange(last_, std::nullopt);
        if (last)
            push(resolver_.finished(*last));
    }
    void push(Block block) {
        if (!isInsertedTable(block))
            start_ = startOf(block);
        result_.push_back(std::move(block));
    }

    ChangeResolver& resolver_;
    std::vector<Block> result_;     // the last one first
    std::optional<Joined> last_;    // goes in front of these, and may still get more text
    std::optional<Position> start_; // of the nearest of these that is no inserted table
};

Block ChangeResolver::finished(const Joined& joined) {
    const Ref<Paragraph>& first = joined.parts.back();
    Paragraph result;
    result.id = first->id;
    setAttrs(result, joined.attrs);
    if (joined.parts.size() > 1 && joined.attrs.mark.sectionBreak)
        sectionEnds_[first->id] = joined.parts.front()->id;
    if (joined.parts.size() == 1) {
        if (joined.attrs.mark.marks == first->mark.marks)
            return first;
        result.text = first->text;
        result.runs = first->runs;
        result.objects = first->objects;
        return std::make_shared<const Paragraph>(std::move(result));
    }
    for (const Ref<Paragraph>& part : joined.parts | std::views::reverse) {
        moved_[part->id].start = {first->id, static_cast<std::uint32_t>(result.text.size())};
        result.text += part->text;
        appendRuns(result.runs, part->runs);
        result.objects.insert(result.objects.end(), part->objects.begin(), part->objects.end());
    }
    return std::make_shared<const Paragraph>(std::move(result));
}

template <class Node> void ChangeResolver::lose(const Node& node) {
    walk(node, [this](BlockId id, const Paragraph* paragraph) {
        if (paragraph)
            lost_.insert(id);
    });
}

Ref<Table> ChangeResolver::table(const Ref<Table>& old) {
    const TableLeft left = resolvedTable(old, scope_, ids_);
    for (const Ref<Row>& row : left.goneRows)
        lose(row);
    for (const Ref<Cell>& cell : left.goneCells)
        lose(cell);
    if (!left.table)
        return nullptr;
    // What a merge that started in such a row shows is in another one now.
    for (std::size_t i = 0; !left.goneRows.empty() && i < left.table->rows.size(); ++i)
        walk(left.table->rows[i], [this](BlockId id, const Paragraph* /*paragraph*/) {
            hasMovedCells_ = lost_.erase(id) > 0 || hasMovedCells_;
        });
    for (const auto& [id, place] : left.dropped) {
        lost_.insert(id);
        instead_.emplace(id, place);
    }
    std::vector<Ref<Row>> rows = left.table->rows;
    for (Ref<Row>& row : rows) {
        std::vector<Ref<Cell>> cells = row->cells;
        for (Ref<Cell>& cell : cells) {
            const BlockList children = list(cell->children, false);
            if (std::ranges::equal(children.chunks(), cell->children.chunks()))
                continue;
            Cell now = *cell;
            now.children = children;
            cell = std::make_shared<const Cell>(std::move(now));
        }
        if (cells == row->cells)
            continue;
        Row now = *row;
        now.cells = std::move(cells);
        row = std::make_shared<const Row>(std::move(now));
    }
    if (rows == left.table->rows)
        return left.table;
    Table now = *left.table;
    now.rows = std::move(rows);
    return std::make_shared<const Table>(std::move(now));
}

// The very same list if nothing in it changes.
BlockList ChangeResolver::list(const BlockList& blocks, bool mustStart) {
    const std::vector<Block> old(blocks.begin(), blocks.end());
    ListBuilder builder(*this);
    for (std::size_t i = old.size(); i-- > 0;) {
        const bool isStart = mustStart && i == 0;
        std::visit(
            [&]<class Node>(const Ref<Node>& node) {
                if constexpr (std::is_same_v<Node, Paragraph>) {
                    const auto* previous = i > 0 ? std::get_if<Ref<Paragraph>>(&old[i - 1]) : nullptr;
                    const bool isLinked =
                        previous && scope_.isReject() && scope_.takenAtEnd(**previous).inserted;
                    bool isEndGoing = false;
                    const Ref<Paragraph> now = withoutChanges(
                        node, isLinked ? (*previous)->mark.marks->inserted->info.get() : nullptr, isEndGoing);
                    builder.add(now, isEndGoing, isStart);
                } else if constexpr (std::is_same_v<Node, Table>) {
                    if (Ref<Table> now = table(node)) // else what is around it are neighbours now
                        builder.add(std::move(now));
                } else if constexpr (std::is_same_v<Node, OpaqueBlock>) {
                    builder.add(node);
                } else {
                    const BlockList children =
                        list(node->children, std::is_same_v<Node, FieldBlock> || isStart);
                    if (std::ranges::equal(children.chunks(), node->children.chunks())) {
                        builder.add(node);
                    } else {
                        Node now = *node;
                        now.children = children;
                        builder.add(std::make_shared<const Node>(std::move(now)));
                    }
                }
            },
            old[i]);
    }
    std::vector<Block> result = builder.take();
    if (result.empty() && !old.empty())
        result.emplace_back(emptyWith(blockId(old.back())));
    return std::ranges::equal(result, old, sameNode) ? blocks : BlockList(result);
}

// --- Documents

// Places in paragraphs that are gone go where NearestLeft says, as with a ReplaceChildren. A paragraph that
// went because it was empty only does so if the end of the paragraph before it, in whatever cell, goes as
// well, and one is left before it in its own cell or container: then one deletion reaches over both, and what
// was in it is where that began. Else what was in it is before the next block, where ListBuilder put it.
void ChangeResolver::placeGone(const BlockList& blocks) {
    NearestLeft nearest;
    std::vector<std::pair<BlockId, std::size_t>> places;
    bool isEndGoing = false;
    std::vector<BlockId> gone;
    walk(blocks, [&](BlockId id, const Paragraph* paragraph, std::size_t depth) {
        nearest.at(depth);
        if (!paragraph)
            return;
        const bool isLost = lost_.contains(id);
        if (isLost || removed_.contains(id))
            gone.push_back(id);
        else
            for (const BlockId each : std::exchange(gone, {}))
                next_.emplace(each, id);
        if (isLost || (isEndGoing && nearest.hasBefore() && removed_.contains(id)))
            places.emplace_back(id, nearest.gone());
        else
            nearest.left({id, 0}, {id, static_cast<std::uint32_t>(paragraph->text.size())});
        const ChangeScope::Taken end = scope_.takenAtEnd(*paragraph);
        isEndGoing = scope_.isReject() ? end.inserted : end.deleted;
    });
    if (places.empty())
        return;
    // Otherwise the empty paragraph that is all there is now.
    const std::vector<Position> found = nearest.take({blockId(blocks.back()), 0});
    for (const auto& [id, place] : places)
        instead_.emplace(id, found[place]);
}

Position ChangeResolver::placeOf(Position old) const {
    for (auto found = instead_.find(old.block); found != instead_.end(); found = instead_.find(old.block))
        old = found->second; // not the same one again: none of them is before what stands for it
    const auto found = moved_.find(old.block);
    if (found == moved_.end())
        return old;
    const auto& [gone, start] = found->second;
    std::uint32_t offset = old.offset;
    const auto after = std::ranges::upper_bound(gone, offset, {}, &Gone::from);
    if (after != gone.begin()) {
        const Gone& last = *std::prev(after);
        offset -= last.before + std::min(offset, last.to) - last.from; // inside it: where it was
    }
    return {start.block, start.offset + offset};
}

// The anchors that are left, where they are in the new stories.
std::vector<AnchorRecord> ChangeResolver::anchorsIn(const Document& old, const StoryMap& stories) const {
    std::unordered_map<BlockId, std::size_t> order; // of the new paragraphs
    if (!next_.empty())
        for (const Ref<Story>& story : stories.all())
            walk(story->blocks, [&order](BlockId id, const Paragraph* paragraph) {
                if (paragraph)
                    order.emplace(id, order.size());
            });
    std::vector<AnchorRecord> result;
    for (std::size_t i = 0; i < old.anchors->size(); ++i) {
        AnchorRecord record = old.anchors->at(i);
        Anchor& anchor = record.anchor;
        const bool isEmpty = anchor.start == anchor.end;
        const auto next = next_.find(anchor.start.block);
        anchor.start = placeOf(anchor.start);
        anchor.end = placeOf(anchor.end);
        // The start went past a table that may go again, but the end is in there: it starts with what is
        // left.
        if (next != next_.end() && order.at(anchor.start.block) > order.at(anchor.end.block))
            anchor.start = placeOf({next->second, 0});
        const bool isLost = !isEmpty && anchor.start == anchor.end; // all that it covered
        if (!isLost || anchor.kind == AnchorKind::OpaqueRange)
            result.push_back(std::move(record));
    }
    return result;
}

Document ChangeResolver::resolved(const Document& document, bool takesPartners) {
    Document result;
    const MarkerRoles complete = takesPartners ? rolesIn(document) : MarkerRoles();
    for (bool isDone = false; !isDone;) {
        moved_.clear();
        lost_.clear();
        removed_.clear();
        instead_.clear();
        next_.clear();
        sectionEnds_.clear();
        result = document;
        std::vector<Ref<Story>> stories;
        for (const Ref<Story>& old : document.stories->all()) {
            const BlockList blocks = list(old->blocks, false);
            if (std::ranges::equal(blocks.chunks(), old->blocks.chunks())) {
                stories.push_back(old);
                continue;
            }
            Story story = *old;
            story.blocks = blocks;
            stories.push_back(std::make_shared<const Story>(std::move(story)));
            if (!lost_.empty() || !removed_.empty())
                placeGone(old->blocks);
        }
        if (!std::ranges::equal(stories, document.stories->all()))
            result.stories = std::make_shared<const StoryMap>(std::move(stories));

        isDone = true;
        if (complete.empty())
            continue;
        const MarkerRoles left = rolesIn(result);
        for (const auto& [pair, roles] : complete)
            if (const auto found = left.find(pair); found != left.end() && found->second != roles)
                isDone = !broken_.insert(pair).second && isDone;
    }

    const Ref<SectionProps>& section = document.finalSection;
    if (section->propsChange && scope_.takesRecord(section->propsChange->info, scope_.touchesFinalSection()))
        result.finalSection = resolvedSection(*section, scope_.isReject());

    auto anchors = std::make_shared<const AnchorTable>(anchorsIn(document, *result.stories));
    if (!std::ranges::equal(anchors->anchors(), document.anchors->anchors()))
        result.anchors = std::move(anchors);
    if (hasMovedCells_)
        result.anchors = withMovedAnchors(document, result);
    return result;
}

} // namespace de
