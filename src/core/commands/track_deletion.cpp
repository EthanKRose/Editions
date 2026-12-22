#include "core/commands/revisions.h"
#include "core/commands/tables.h"
#include "core/edit/block_path.h"
#include "core/model/walk.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <utility>
#include <variant>
#include <vector>

// Deleting with tracking on (SPEC 6.4), in the order of SPEC 6.5: the text, the rows, and last the paragraph
// marks, from the last to the first.

namespace de {

namespace {

bool isDeleted(const Ref<RevisionMarks>& marks) { return marks && marks->deleted; }

// Finds the tables that lie wholly between the paragraphs with the ends of a range, or all of a story.
// Recurses with the nesting of blocks, which importers and commands cap (SPEC 5.5, 8.6).
class CoveredTables {
public:
    CoveredTables(const Range& range, bool isStory)
        : from_(range.from.block), to_(range.to.block), isStory_(isStory), isInside_(isStory) {}

    void add(const BlockList& blocks) {
        for (const Block& block : blocks)
            std::visit([this](const auto& node) { add(*node); }, block);
    }

    std::vector<Ref<Row>> rows;  // of these tables, an outer one before those in its cells
    std::vector<BlockId> tables; // in the same order

private:
    void add(const Paragraph& paragraph) {
        if (!isStory_ && (paragraph.id == from_ || paragraph.id == to_))
            isInside_ = paragraph.id == from_;
    }
    void add(const Table& table) {
        const bool wasInside = isInside_;
        const std::size_t firstRow = rows.size();
        const std::size_t place = tables.size();
        rows.insert(rows.end(), table.rows.begin(), table.rows.end());
        tables.push_back(table.id);
        for (const Ref<Row>& row : table.rows)
            for (const Ref<Cell>& cell : row->cells)
                add(cell->children);
        if (wasInside && isInside_)
            return;
        const auto begin = rows.begin() + static_cast<std::ptrdiff_t>(firstRow);
        rows.erase(begin, begin + static_cast<std::ptrdiff_t>(table.rows.size()));
        tables.erase(tables.begin() + static_cast<std::ptrdiff_t>(place));
    }
    void add(const Wrapper& wrapper) { add(wrapper.children); }
    void add(const FieldBlock& block) { add(block.children); }
    void add(const OpaqueBlock& /*block*/) {}

    BlockId from_, to_;
    bool isStory_, isInside_;
};

} // namespace

Ref<RevisionMarks> Revisions::deletedMarks(const Ref<RevisionMarks>& marks) {
    const auto withDeleted = [this](RevisionMarks result) {
        result.deleted = ChangeMark{info(), {}};
        return std::make_shared<const RevisionMarks>(std::move(result));
    };
    if (marks)
        return withDeleted(*marks);
    if (!onlyDeleted_)
        onlyDeleted_ = withDeleted({});
    return onlyDeleted_;
}

bool Revisions::goesForReal(const InlineObject& object, const Ref<RevisionMarks>& marks) const {
    if (!isMine(marks))
        return false;
    if (shared_.empty())
        return true;
    PairCounts own; // more than one in a saved field result
    countPairs({object}, own);
    return std::ranges::none_of(own, [this](const auto& pair) { return shared_.contains(pair.first); });
}

void Revisions::deleteText(Draft& draft, BlockId id, std::uint32_t from, std::uint32_t to) {
    const Ref<Paragraph> paragraph = findParagraph(draft.document(), id);
    if (!paragraph)
        return;
    SetRuns marked{id, from, to};
    bool isChanged = false;
    std::vector<ReplaceText> mine;
    const auto add = [&](const Run& run, std::uint32_t start, std::uint32_t end, bool isReal) {
        if (start >= end)
            return;
        Run now = run;
        now.end = end - from;
        if (isReal) {
            if (!mine.empty() && mine.back().to == start)
                mine.back().to = end;
            else
                mine.push_back({id, start, end});
        } else if (!isDeleted(run.marks)) {
            now.marks = deletedMarks(run.marks);
            isChanged = true;
        }
        marked.runs.push_back(std::move(now));
    };
    std::uint32_t begin = 0;
    std::size_t object = 0;
    for (const Run& run : paragraph->runs) {
        std::uint32_t start = std::max(begin, from);
        const std::uint32_t end = std::min(run.end, to);
        const bool isReal = isMine(run.marks);
        if (!shared_.empty()) {
            for (std::uint32_t i = begin; i < run.end; ++i) {
                if (paragraph->text[i] != objectCharacter)
                    continue;
                const InlineObject& held = paragraph->objects[object++];
                if (!isReal || i < start || i >= end || goesForReal(held, run.marks))
                    continue;
                add(run, start, i, true);
                add(run, i, i + 1, false);
                start = i + 1;
            }
        }
        add(run, start, end, isReal);
        begin = run.end;
    }
    if (isChanged)
        draft.add(marked);
    for (const ReplaceText& step : mine | std::views::reverse)
        draft.add(step);
}

void Revisions::deleteRows(Draft& draft, BlockId table) {
    const auto rowsNow = [&draft, table] {
        const std::optional<BlockPath> path = findNode(draft.document(), table);
        return path ? std::get<Ref<Table>>(path->levels.front().node)->rows : std::vector<Ref<Row>>();
    };
    const std::vector<Ref<Row>> rows = rowsNow(); // none if it was in a row that is gone
    std::vector<bool> isGoing;
    isGoing.reserve(rows.size());
    for (const Ref<Row>& row : rows)
        isGoing.push_back(isMine(row->marks));
    if (std::ranges::find(isGoing, true) != isGoing.end())
        replaceRows(draft, table, withoutRows(rows, isGoing));
    for (const Ref<Row>& row : rowsNow())
        if (!isDeleted(row->marks))
            draft.add(SetBlockAttrs{
                row->id, RowAttrs{row->props, deletedMarks(row->marks), row->propsChange, row->shells}});
}

void Revisions::deleteMark(Draft& draft, BlockId id) {
    const Ref<Paragraph> paragraph = findParagraph(draft.document(), id);
    if (!paragraph)
        return;
    if (isMine(paragraph->mark.marks)) {
        rejectParagraphMark(draft, id);
    } else if (!isDeleted(paragraph->mark.marks)) {
        ParagraphAttrs attrs = attrsOf(*paragraph);
        attrs.mark.marks = deletedMarks(attrs.mark.marks);
        draft.add(SetBlockAttrs{id, std::move(attrs)});
    }
}

PairCounts Revisions::sharedPairs(const Story& story) const {
    PairCounts result;
    for (std::size_t known = 1; known != result.size();) { // a saved field result links the fields in it
        known = result.size();
        walk(story.blocks, [&](BlockId /*id*/, const Paragraph* paragraph) {
            if (!paragraph || paragraph->objects.empty())
                return;
            std::size_t object = 0;
            for (std::uint32_t i = 0; i < paragraph->text.size(); ++i) {
                if (paragraph->text[i] != objectCharacter)
                    continue;
                PairCounts own;
                countPairs({paragraph->objects[object++]}, own);
                if (!isMine(runAt(*paragraph, i).marks) ||
                    std::ranges::any_of(own, [&](const auto& pair) { return result.contains(pair.first); }))
                    result.merge(own);
            }
        });
    }
    return result;
}

void Revisions::deletePartners(Draft& draft, PairCounts pairs) {
    const std::optional<BlockPath> path = findNode(draft.document(), draft.caret().block);
    if (!path)
        return;
    for (bool isDone = pairs.empty(); !isDone;) {
        isDone = true;
        const Ref<Story> story = draft.document().stories->find(path->story->id);
        walk(story->blocks, [&](BlockId id, const Paragraph* paragraph) {
            if (!paragraph)
                return;
            std::size_t object = paragraph->objects.size();
            for (std::size_t i = paragraph->text.size(); object > 0 && i-- > 0;) {
                if (paragraph->text[i] != objectCharacter)
                    continue;
                PairCounts own;
                countPairs({paragraph->objects[--object]}, own);
                const auto offset = static_cast<std::uint32_t>(i);
                const Ref<RevisionMarks>& marks = runAt(*paragraph, offset).marks;
                if ((isDeleted(marks) && !goesForReal(paragraph->objects[object], marks)) ||
                    std::ranges::none_of(own, [&](const auto& pair) { return pairs.contains(pair.first); }))
                    continue;
                deleteText(draft, id, offset, offset + 1);
                pairs.merge(own);
                isDone = false;
            }
        });
    }
}

void Revisions::deleteRange(Draft& draft, const Range& range, bool isSelection, BlockId kept) {
    if (!isOn()) {
        if (!isSelection || !deleteStory(draft, range))
            de::deleteRange(draft, range);
        return;
    }
    const auto& [from, to] = range;
    const Document before = draft.document(); // holds the paragraphs
    const std::optional<BlockPath> path = findNode(before, from.block);
    if (!path || range.isEmpty())
        return;

    std::vector<const Paragraph*> paragraphs;
    CoveredTables covered(range, isSelection && coversStory(before, range));
    std::set<BlockId> gone; // paragraphs in rows that go
    if (from.block == to.block) {
        paragraphs.push_back(std::get<Ref<Paragraph>>(path->levels.front().node).get());
    } else {
        paragraphs = paragraphsIn(before, range);
        covered.add(path->story->blocks);
        for (const Ref<Row>& row : covered.rows)
            if (isMine(row->marks))
                walk(row, [&gone](BlockId id, const Paragraph* paragraph) {
                    if (paragraph)
                        gone.insert(id);
                });
    }

    const auto partOf = [&from, &to](const Paragraph& paragraph) {
        return std::pair(paragraph.id == from.block ? from.offset : 0,
                         paragraph.id == to.block ? to.offset
                                                  : static_cast<std::uint32_t>(paragraph.text.size()));
    };
    PairCounts pairs; // of the field markers that go or are marked
    for (const Paragraph* paragraph : paragraphs) {
        if (paragraph->objects.empty())
            continue;
        const auto [start, end] = partOf(*paragraph);
        std::uint32_t begin = 0;
        for (const Run& run : paragraph->runs) {
            const std::uint32_t first = std::max(begin, start);
            const std::uint32_t last = std::min(run.end, end);
            begin = run.end;
            if (first < last && (gone.contains(paragraph->id) || isMine(run.marks) || !isDeleted(run.marks)))
                countPairs(sliceOf(*paragraph, first, last).objects, pairs);
        }
    }
    shared_ = pairs.empty() ? PairCounts() : sharedPairs(*path->story);
    for (const Paragraph* paragraph : paragraphs)
        if (const auto [start, end] = partOf(*paragraph); start < end && !gone.contains(paragraph->id))
            deleteText(draft, paragraph->id, start, end);
    for (const BlockId table : covered.tables)
        deleteRows(draft, table);
    // Before the marks, since a paragraph with nothing else is empty for the join.
    deletePartners(draft, std::move(pairs));
    deleteLoneMarkers(draft, before); // of those of others that were in a row of mine
    // If the one with the end of the range goes as well, one before it may have to stay.
    const std::optional<BlockPath> last = findNode(draft.document(), to.block);
    const Ref<Paragraph> end = findParagraph(draft.document(), to.block);
    const bool isLastGoing = last && end && isDeleted(end->mark.marks);
    const auto mustStay = [&draft, &last, isLastGoing](BlockId id) {
        const std::optional<BlockPath> own = isLastGoing ? findNode(draft.document(), id) : std::nullopt;
        return own && parentOf(*own) == parentOf(*last) && isLastBetweenTables(draft.document(), id);
    };
    for (const Paragraph* paragraph : paragraphs | std::views::reverse)
        if (paragraph->id != to.block && paragraph->id != kept && !gone.contains(paragraph->id) &&
            !mustStay(paragraph->id))
            deleteMark(draft, paragraph->id);
}

void rejectParagraphMark(Draft& draft, BlockId id) {
    const std::optional<BlockPath> path = findNode(draft.document(), id);
    const Ref<Paragraph> paragraph = findParagraph(draft.document(), id);
    if (!path || !paragraph)
        return;
    const BlockList& siblings = *path->siblings();
    const std::size_t index = path->levels.front().index + 1;
    const auto* held = index < siblings.size() ? std::get_if<Ref<Paragraph>>(&siblings.at(index)) : nullptr;
    const Ref<RevisionMarks>& marks = paragraph->mark.marks;
    if (held && marks && marks->inserted) {
        // The first paragraph still has what Enter changed in the second, with the older records.
        const Ref<RevisionInfo>& info = marks->inserted->info;
        const Paragraph& next = **held;
        ParagraphAttrs attrs = attrsOf(next);
        const Ref<RevisionMarks>& nextMarks = next.mark.marks;
        // Enter leaves no record if it gives back what was there before an older change.
        const Ref<PropsChange<ParagraphProps>>& older = paragraph->propsChange;
        const Ref<PropsChange<RunProps>>& olderLook = marks->formatted;
        const bool isProps =
            next.propsChange ? next.propsChange->info == info
                             : older && older->info->dateText <= info->dateText && *older->old == *next.props;
        const bool isMark = nextMarks && nextMarks->formatted
                                ? nextMarks->formatted->info == info
                                : olderLook && *olderLook->old == *next.mark.props;
        if (isProps) {
            attrs.props = paragraph->props;
            attrs.propsChange = older;
        }
        if (isMark) {
            RevisionMarks rest = nextMarks ? *nextMarks : RevisionMarks();
            rest.formatted = olderLook;
            attrs.mark.props = paragraph->mark.props;
            attrs.mark.marks = rest.inserted || rest.deleted || rest.formatted
                                   ? std::make_shared<const RevisionMarks>(rest)
                                   : nullptr;
        }
        if (isProps || isMark)
            draft.add(SetBlockAttrs{next.id, std::move(attrs)});
    }
    removeParagraphMark(draft, id, true);
}

} // namespace de
