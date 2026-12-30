#include "core/commands/track_deletion.h"
#include "core/commands/table_grid.h"
#include "core/edit/block_path.h"
#include "core/model/walk.h"

#include <algorithm>
#include <cstddef>
#include <map>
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

// Finds the tables that lie wholly between the paragraphs with the ends of a range, or all of a story, and
// those that hold any paragraph of it. Recurses with the nesting of blocks, which importers and commands cap
// (SPEC 5.5, 8.6).
class CoveredTables {
public:
    CoveredTables(const Range& range, bool isStory)
        : from_(range.from.block), to_(range.to.block), isStory_(isStory), isInside_(isStory) {}

    void add(const BlockList& blocks) {
        for (const Block& block : blocks)
            std::visit([this](const auto& node) { add(node); }, block);
    }

    std::vector<Ref<Table>> covered;
    std::vector<Ref<Table>> touched; // only the outermost ones

private:
    void add(const Ref<Paragraph>& paragraph) {
        const bool isEnd = paragraph->id == from_ || paragraph->id == to_;
        isTouched_ = isTouched_ || isEnd;
        if (!isStory_ && isEnd)
            isInside_ = paragraph->id == from_;
    }
    void add(const Ref<Table>& table) {
        const bool wasInside = isInside_;
        if (depth_++ == 0)
            isTouched_ = isInside_;
        for (const Ref<Row>& row : table->rows)
            for (const Ref<Cell>& cell : row->cells)
                add(cell->children);
        if (wasInside && isInside_)
            covered.push_back(table);
        if (--depth_ == 0 && isTouched_)
            touched.push_back(table);
    }
    void add(const Ref<Wrapper>& wrapper) { add(wrapper->children); }
    void add(const Ref<FieldBlock>& block) { add(block->children); }
    void add(const Ref<OpaqueBlock>& /*block*/) {}

    BlockId from_, to_;
    bool isStory_, isInside_, isTouched_ = false;
    int depth_ = 0;
};

// Calls visit() for the cells of a row whose content goes when the rows up to `end` do: not for one that goes
// on below them, where its content stays (withoutRows()).
template <class Visit>
void eachCellGoing(const Table& table, std::size_t row, std::size_t end, const Visit& visit) {
    const std::vector<Ref<Cell>>& cells = table.rows[row]->cells;
    for (std::size_t i = 0; i < cells.size(); ++i)
        if (continues(*cells[i]) || mergedRows(table.rows, row, i).second <= end)
            visit(*cells[i]);
}

// Whether the paragraph's end has nothing to join with now, but will once an inserted table behind it is
// rejected. If that is because of an empty paragraph that may go, there is no need to wait.
bool isBeforeInsertedTable(const Document& document, BlockId id) {
    const std::optional<BlockPath> path = findNode(document, id);
    if (!path)
        return false;
    const BlockList& siblings = *path->siblings();
    const std::size_t next = path->levels.front().index + 1;
    if (next == siblings.size() || !isInsertedTable(siblings.at(next)))
        return false;
    const bool isEmpty = std::get<Ref<Paragraph>>(path->levels.front().node)->text.empty();
    return !isEmpty || !mayGoFromStart(*path, siblings.at(next));
}

} // namespace

// What is left of the segments.
InlineSlice Revisions::leftOf(const Paragraph& paragraph, std::span<const Segment> segments) {
    InlineSlice result;
    for (const Segment& segment : segments) {
        if (segment.isReal)
            continue;
        const std::u16string_view text =
            std::u16string_view(paragraph.text).substr(segment.from, segment.to - segment.from);
        result.text += text;
        Run run = segment.run;
        run.end = segment.to - segment.from;
        appendRuns(result.runs, {run});
        const auto object = paragraph.objects.begin() + static_cast<std::ptrdiff_t>(segment.object);
        result.objects.insert(result.objects.end(), object,
                              object + std::ranges::count(text, objectCharacter));
    }
    return result;
}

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

std::optional<Run> Revisions::deleted(Run run) {
    if (!isOn() || isMine(run.marks))
        return {};
    run.marks = deletedMarks(run.marks);
    return run;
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

std::vector<Revisions::Segment> Revisions::segmentsOf(const Paragraph& paragraph, std::uint32_t from,
                                                      std::uint32_t to) {
    std::vector<Segment> result;
    std::size_t object = 0;
    const auto add = [&](const Run& run, std::uint32_t start, std::uint32_t end, bool isReal) {
        if (start >= end)
            return;
        Segment segment{start, end, object, run, isReal, false};
        if (!isReal && !isDeleted(run.marks)) {
            segment.run.marks = deletedMarks(run.marks);
            segment.isChanged = true;
        }
        const std::u16string_view text = std::u16string_view(paragraph.text).substr(start, end - start);
        object += static_cast<std::size_t>(std::ranges::count(text, objectCharacter));
        result.push_back(std::move(segment));
    };
    std::uint32_t begin = 0;
    for (const Run& run : paragraph.runs) {
        std::uint32_t start = std::max(begin, from);
        const std::uint32_t end = std::min(run.end, to);
        const std::u16string_view before =
            std::u16string_view(paragraph.text).substr(begin, std::min(start, run.end) - begin);
        object += static_cast<std::size_t>(std::ranges::count(before, objectCharacter));
        const bool isReal = isMine(run.marks);
        for (std::uint32_t i = start; isReal && !shared_.empty() && i < end; ++i) {
            if (paragraph.text[i] != objectCharacter)
                continue;
            const std::u16string_view passed = std::u16string_view(paragraph.text).substr(start, i - start);
            const auto held = object + static_cast<std::size_t>(std::ranges::count(passed, objectCharacter));
            if (goesForReal(paragraph.objects[held], run.marks))
                continue;
            add(run, start, i, true);
            add(run, i, i + 1, false);
            start = i + 1;
        }
        add(run, start, end, isReal);
        begin = run.end;
    }
    return result;
}

Ref<Paragraph> Revisions::deletedIn(const Paragraph& paragraph, std::uint32_t from, std::uint32_t to) {
    const auto length = static_cast<std::uint32_t>(paragraph.text.size());
    InlineSlice result = sliceOf(paragraph, 0, from);
    for (const InlineSlice& piece :
         {leftOf(paragraph, segmentsOf(paragraph, from, to)), sliceOf(paragraph, to, length)}) {
        result.text += piece.text;
        appendRuns(result.runs, piece.runs);
        result.objects.insert(result.objects.end(), piece.objects.begin(), piece.objects.end());
    }
    Paragraph changed = paragraph;
    changed.text = std::move(result.text);
    changed.runs = std::move(result.runs);
    changed.objects = std::move(result.objects);
    return std::make_shared<const Paragraph>(std::move(changed));
}

void Revisions::deleteText(Draft& draft, BlockId id, std::uint32_t from, std::uint32_t to) {
    const Ref<Paragraph> paragraph = findParagraph(draft.document(), id);
    if (!paragraph)
        return;
    const std::vector<Segment> segments = segmentsOf(*paragraph, from, to);
    if (std::ranges::any_of(segments, &Segment::isChanged)) {
        SetRuns marked{id, from, to};
        for (const Segment& segment : segments) {
            marked.runs.push_back(segment.run);
            marked.runs.back().end = segment.to - from;
        }
        draft.add(marked);
    }

    struct Piece { // of text that goes for real: these segments, and all between them
        std::size_t first, last;
    };
    std::vector<Piece> pieces;
    for (std::size_t i = 0; i < segments.size(); ++i) {
        if (!segments[i].isReal)
            continue;
        if (!pieces.empty() && pieces.back().last + 1 == i)
            pieces.back().last = i;
        else
            pieces.push_back({i, i});
    }
    if (pieces.empty())
        return;
    // Each step copies the paragraph, so one takes as many pieces as it can and puts back what is between
    // them. It must not reach over a place in the paragraph, which would move.
    std::vector<std::uint32_t> places;
    if (pieces.size() > 1) {
        for (const Anchor& anchor : draft.document().anchors->anchors())
            for (const Position& end : {anchor.start, anchor.end})
                if (end.block == id)
                    places.push_back(end.offset);
        if (draft.caret().block == id)
            places.push_back(draft.caret().offset);
        std::ranges::sort(places);
    }
    const auto isFree = [&](const Piece& a, const Piece& b) {
        const auto place = std::ranges::lower_bound(places, segments[a.first].from);
        return place == places.end() || *place > segments[b.last].to;
    };
    while (!pieces.empty()) { // from the last one on, so that offsets stay
        Piece all = pieces.back();
        pieces.pop_back();
        for (; !pieces.empty() && isFree(pieces.back(), all); pieces.pop_back())
            all.first = pieces.back().first;
        const std::span<const Segment> replaced =
            std::span(segments).subspan(all.first, all.last - all.first + 1);
        draft.add(ReplaceText{id, replaced.front().from, replaced.back().to, leftOf(*paragraph, replaced)});
    }
}

void Revisions::deleteMark(Draft& draft, BlockId id) {
    const Ref<Paragraph> paragraph = findParagraph(draft.document(), id);
    if (!paragraph)
        return;
    if (isMine(paragraph->mark.marks) && !isBeforeInsertedTable(draft.document(), id)) {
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

void Revisions::deletePartners(Draft& draft, const PairCounts& pairs) {
    const std::optional<BlockPath> path =
        pairs.empty() ? std::nullopt : findNode(draft.document(), draft.caret().block);
    if (!path)
        return;
    struct Partner {
        std::uint32_t offset;
        Ref<Field> field; // the one that holds it, changed; null for a marker in the text
    };
    std::map<BlockId, std::vector<Partner>> found; // the last ones first
    std::map<BlockId, Ref<Paragraph>> changed;
    const Ref<Story> story = draft.document().stories->find(path->story->id);
    walk(story->blocks, [&](BlockId id, const Paragraph* paragraph) {
        if (!paragraph)
            return;
        std::size_t index = paragraph->objects.size();
        for (std::size_t i = paragraph->text.size(); index > 0 && i-- > 0;) {
            if (paragraph->text[i] != objectCharacter)
                continue;
            const InlineObject& object = paragraph->objects[--index];
            PairCounts own;
            countPairs({object}, own);
            const auto offset = static_cast<std::uint32_t>(i);
            const Ref<RevisionMarks>& marks = runAt(*paragraph, offset).marks;
            const bool isReal = goesForReal(object, marks);
            if ((isDeleted(marks) && !isReal) ||
                std::ranges::none_of(own, [&](const auto& pair) { return pairs.contains(pair.first); }))
                continue;
            const auto* held = std::get_if<Ref<Field>>(&object);
            if (!held) {
                found[id].push_back({offset, nullptr});
                Ref<Paragraph>& now = changed[id];
                now = deletedIn(now ? *now : *paragraph, offset, offset + 1);
                continue;
            }
            // The field stays with its text (SPEC 4.6).
            Ref<Field> field = withMarkers(*held, [&](PairId pair, const Run& run) -> std::optional<Run> {
                if (!pairs.contains(pair) || (isDeleted(run.marks) && !isReal))
                    return run;
                if (isReal)
                    return {};
                Run marked = run;
                marked.marks = deletedMarks(run.marks);
                return marked;
            });
            if (field == *held) // it is marked already
                continue;
            Ref<Paragraph>& now = changed[id];
            now = withObject(now ? *now : *paragraph, offset, field);
            found[id].push_back({offset, std::move(field)});
        }
    });
    replaceInTables(draft, *story, changed);
    for (const auto& [id, paragraph] : changed)
        for (const auto& [offset, field] : found[id]) {
            if (field)
                draft.add(ReplaceObject{id, offset, field});
            else
                deleteText(draft, id, offset, offset + 1);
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

    Deletion deletion;
    deletion.first = from.block;
    deletion.last = to.block;
    std::vector<const Paragraph*> paragraphs;
    if (from.block == to.block) {
        paragraphs.push_back(std::get<Ref<Paragraph>>(path->levels.front().node).get());
    } else {
        paragraphs = paragraphsIn(before, range);
        CoveredTables tables(range, isSelection && coversStory(before, range));
        tables.add(path->story->blocks);
        deletion.tables = std::move(tables.touched);
        for (const Ref<Table>& table : tables.covered)
            addRows(deletion, *table, {0, table->rows.size()});
    }
    for (const Paragraph* paragraph : paragraphs) {
        const auto length = static_cast<std::uint32_t>(paragraph->text.size());
        deletion.parts.push_back({paragraph, paragraph->id == from.block ? from.offset : 0,
                                  paragraph->id == to.block ? to.offset : length,
                                  paragraph->id != to.block && paragraph->id != kept});
    }
    carryOut(draft, before, *path->story, deletion);
}

void Revisions::deleteRows(Draft& draft, const TableArea& area) {
    const Document before = draft.document(); // holds the paragraphs
    const std::optional<BlockPath> path = findNode(before, area.table->id);
    if (!path)
        return;
    Deletion deletion;
    deletion.tables.push_back(area.table);
    addRows(deletion, *area.table, {area.firstRow, area.endRow});
    CoveredTables nested({}, true);
    for (std::size_t i = area.firstRow; i < area.endRow; ++i)
        eachCellGoing(*area.table, i, area.endRow, [&](const Cell& cell) {
            nested.add(cell.children);
            walk(cell.children, [&deletion](BlockId /*id*/, const Paragraph* paragraph) {
                if (paragraph)
                    deletion.parts.push_back(
                        {paragraph, 0, static_cast<std::uint32_t>(paragraph->text.size()), true});
            });
        });
    for (const Ref<Table>& table : nested.covered)
        addRows(deletion, *table, {0, table->rows.size()});
    const DroppedParagraphs dropped = carryOut(draft, before, *path->story, deletion);
    moveAnchors(draft, before, dropped); // for rows of mine
}

void Revisions::deleteCells(Draft& draft, const SelectedCells& selected) {
    const Document before = draft.document(); // holds the paragraphs
    const std::optional<BlockPath> path = findNode(before, selected.area.table->id);
    if (!path)
        return;
    Deletion deletion;
    deletion.tables.push_back(selected.area.table);
    CoveredTables nested({}, true);
    for (const Ref<Cell>& cell : selected.cells) {
        nested.add(cell->children);
        walk(cell->children, [&deletion](BlockId /*id*/, const Paragraph* paragraph) {
            if (paragraph)
                deletion.parts.push_back(
                    {paragraph, 0, static_cast<std::uint32_t>(paragraph->text.size()), true});
        });
        deletion.parts.back().isEndGoing = false;
    }
    for (const Ref<Table>& table : nested.covered)
        addRows(deletion, *table, {0, table->rows.size()});
    carryOut(draft, before, *path->story, deletion);
}

void Revisions::addRows(Deletion& deletion, const Table& table, const Rows& rows) const {
    deletion.rows.emplace(table.id, rows);
    for (std::size_t i = rows.first; i < rows.end; ++i)
        if (isMine(table.rows[i]->marks))
            eachCellGoing(table, i, rows.end, [&deletion](const Cell& cell) {
                walk(cell.children, [&deletion](BlockId id, const Paragraph* paragraph) {
                    if (paragraph)
                        deletion.gone.insert(id);
                });
            });
}

DroppedParagraphs Revisions::carryOut(Draft& draft, const Document& before, const Story& story,
                                      const Deletion& deletion) {
    PairCounts pairs; // of the field markers that go or are marked
    for (const Part& part : deletion.parts) {
        const Paragraph& paragraph = *part.paragraph;
        if (paragraph.objects.empty())
            continue;
        const bool isGone = deletion.gone.contains(paragraph.id);
        std::uint32_t begin = 0;
        for (const Run& run : paragraph.runs) {
            const std::uint32_t first = std::max(begin, part.from);
            const std::uint32_t last = std::min(run.end, part.to);
            begin = run.end;
            if (first < last && (isGone || isMine(run.marks) || !isDeleted(run.marks)))
                countPairs(sliceOf(paragraph, first, last).objects, pairs);
        }
    }
    shared_ = pairs.empty() ? PairCounts() : sharedPairs(story);

    // If the paragraph with the end of the range goes as well, one before it may have to stay.
    const std::optional<BlockPath> last = findNode(before, deletion.last);
    const Ref<Paragraph> end = findParagraph(before, deletion.last);
    const std::optional<ParentId> around =
        last && end && isDeleted(end->mark.marks) ? std::optional(parentOf(*last)) : std::nullopt;

    Tables tables{{}, deletion.rows, {deletion.first, deletion.last}, {}, deletion.gone, deletion.gone};
    if (around && std::holds_alternative<BlockId>(*around))
        tables.waiting = std::get<BlockId>(*around);
    if (!deletion.tables.empty())
        markTables(draft, deletion, tables);
    for (const Part& part : deletion.parts)
        if (part.from < part.to && !tables.done.contains(part.paragraph->id))
            deleteText(draft, part.paragraph->id, part.from, part.to);
    // Before the marks, since a paragraph with nothing else is empty for the join.
    deletePartners(draft, pairs);
    deleteLoneMarkers(draft, before); // of those of others that were in a row of mine
    const auto mustStay = [&draft, &around](BlockId id) {
        const std::optional<BlockPath> own = around ? findNode(draft.document(), id) : std::nullopt;
        return own && parentOf(*own) == *around && isLastBetweenTables(draft.document(), id);
    };
    for (const Part& part : deletion.parts | std::views::reverse) {
        const BlockId id = part.paragraph->id;
        if (part.isEndGoing && !tables.ended.contains(id) && !mustStay(id))
            deleteMark(draft, id);
    }
    return std::move(tables.dropped);
}

} // namespace de
