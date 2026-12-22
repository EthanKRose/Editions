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

    std::vector<const Table*> tables; // an outer one before those in its cells

private:
    void add(const Paragraph& paragraph) {
        if (!isStory_ && (paragraph.id == from_ || paragraph.id == to_))
            isInside_ = paragraph.id == from_;
    }
    void add(const Table& table) {
        const bool wasInside = isInside_;
        const std::size_t place = tables.size();
        tables.push_back(&table);
        for (const Ref<Row>& row : table.rows)
            for (const Ref<Cell>& cell : row->cells)
                add(cell->children);
        if (!wasInside || !isInside_)
            tables.erase(tables.begin() + static_cast<std::ptrdiff_t>(place));
    }
    void add(const Wrapper& wrapper) { add(wrapper.children); }
    void add(const FieldBlock& block) { add(block.children); }
    void add(const OpaqueBlock& /*block*/) {}

    BlockId from_, to_;
    bool isStory_, isInside_;
};

// Whether the paragraph's end has nothing to join with now, but will once an inserted table behind it is
// rejected. If that is because of an empty paragraph that may go, there is no need to wait.
bool isBeforeInsertedTable(const Document& document, BlockId id) {
    const std::optional<BlockPath> path = findNode(document, id);
    if (!path)
        return false;
    const BlockList& siblings = *path->siblings();
    const std::size_t next = path->levels.front().index + 1;
    const auto* table = next < siblings.size() ? std::get_if<Ref<Table>>(&siblings.at(next)) : nullptr;
    if (!table || !std::ranges::all_of(
                      (*table)->rows, [](const Ref<Row>& row) { return row->marks && row->marks->inserted; }))
        return false;
    const bool isEmpty = std::get<Ref<Paragraph>>(path->levels.front().node)->text.empty();
    return !isEmpty || !mayGoFromStart(*path, *table);
}

// The properties that the paragraph has if the tracked change of them is rejected.
const Ref<ParagraphProps>& firstProps(const Paragraph& paragraph) {
    return paragraph.propsChange ? paragraph.propsChange->old : paragraph.props;
}

bool hasOldText(const Paragraph& paragraph) {
    return std::ranges::any_of(paragraph.runs,
                               [](const Run& run) { return !run.marks || !run.marks->inserted; });
}

} // namespace

// Rows of one table.
struct Revisions::Rows {
    BlockId table;
    std::size_t first = 0, end = 0;
};

struct Revisions::Tables {
    std::set<BlockId> held;   // paragraphs with a place in them, of which no text may go here
    std::set<BlockId> done;   // paragraphs that need no other step, or only one for their end; tables
    std::vector<Rows> losing; // of which those that are mine go for real
};

struct Revisions::Deletion {
    struct Part {
        const Paragraph* paragraph = nullptr;
        std::uint32_t from = 0, to = 0;
    };

    std::vector<Part> parts;             // all paragraphs with what goes of their text, in reading order
    std::vector<const Paragraph*> marks; // those whose end goes, in the same order
    std::vector<Rows> rows;              // that go with all in them; those of an outer table first
    std::set<BlockId> gone = {};         // the paragraphs in those of these rows that are mine
    BlockId last = {};                   // the paragraph with the end of a range, whose own end stays
};

struct Revisions::Segment {
    std::uint32_t from, to;
    std::size_t object; // the index of the first one in it
    Run run;            // marked, if that is new; the end is not set
    bool isReal;        // it goes for real
    bool isChanged;     // the marks are new
};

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

// The nodes are the very same if nothing in them changes.
Ref<Paragraph> Revisions::marked(const Ref<Paragraph>& paragraph, Tables& tables) {
    const std::vector<Segment> segments =
        segmentsOf(*paragraph, 0, static_cast<std::uint32_t>(paragraph->text.size()));
    const bool isLosing = std::ranges::any_of(segments, &Segment::isReal);
    if (isLosing && tables.held.contains(paragraph->id))
        return paragraph;
    tables.done.insert(paragraph->id);
    const bool isEndMarked = !isMine(paragraph->mark.marks) && !isDeleted(paragraph->mark.marks);
    if (!isLosing && !isEndMarked && std::ranges::none_of(segments, &Segment::isChanged))
        return paragraph;
    Paragraph result = *paragraph;
    InlineSlice left = leftOf(*paragraph, segments);
    result.text = std::move(left.text);
    result.runs = std::move(left.runs);
    result.objects = std::move(left.objects);
    if (isEndMarked)
        result.mark.marks = deletedMarks(result.mark.marks);
    return std::make_shared<const Paragraph>(std::move(result));
}

Ref<OpaqueBlock> Revisions::marked(const Ref<OpaqueBlock>& block, Tables& /*tables*/) { return block; }

Ref<Table> Revisions::marked(const Ref<Table>& table, Tables& tables) {
    return marked(table, 0, table->rows.size(), tables);
}

Ref<Table> Revisions::marked(const Ref<Table>& table, std::size_t first, std::size_t end, Tables& tables) {
    tables.done.insert(table->id);
    std::vector<Ref<Row>> rows = table->rows;
    bool isLosing = false;
    for (std::size_t i = first; i < end; ++i) {
        if (isMine(rows[i]->marks)) { // with the tables in it
            walk(rows[i], [&tables](BlockId id, const Paragraph* /*paragraph*/) { tables.done.insert(id); });
            isLosing = true;
        } else {
            rows[i] = marked(rows[i], tables);
        }
    }
    if (isLosing)
        tables.losing.push_back({table->id, first, end});
    if (rows == table->rows)
        return table;
    Table result = *table;
    result.rows = std::move(rows);
    return std::make_shared<const Table>(std::move(result));
}

// Of a container, row or cell.
template <class Node> Ref<Node> Revisions::marked(const Ref<Node>& node, Tables& tables) {
    Node copy = *node;
    bool isChanged = false;
    if constexpr (holdsBlocks<Node>) {
        std::vector<Block> children;
        for (const Block& block : node->children) {
            children.push_back(
                std::visit([&](const auto& child) { return Block(marked(child, tables)); }, block));
            isChanged = isChanged || !sameNode(children.back(), block);
        }
        if (isChanged)
            copy.children = BlockList(children);
    } else {
        static_assert(std::is_same_v<Node, Row>);
        for (Ref<Cell>& cell : copy.cells) {
            const Ref<Cell> now = marked(cell, tables);
            isChanged = isChanged || now != cell;
            cell = now;
        }
        if (!isDeleted(copy.marks)) {
            copy.marks = deletedMarks(copy.marks);
            isChanged = true;
        }
    }
    return isChanged ? std::make_shared<const Node>(std::move(copy)) : node;
}

void Revisions::markRows(Draft& draft, const std::vector<Rows>& all, Tables& tables) {
    tables.held.insert(draft.caret().block);
    for (const Anchor& anchor : draft.document().anchors->anchors())
        tables.held.insert({anchor.start.block, anchor.end.block});
    const auto find = [&draft](BlockId id) {
        const std::optional<BlockPath> path = findNode(draft.document(), id);
        return path ? std::get<Ref<Table>>(path->levels.front().node) : nullptr;
    };
    for (const auto& [id, first, end] : all) {
        const Ref<Table> table = tables.done.contains(id) ? nullptr : find(id); // else in another one
        const Ref<Table> now = table ? marked(table, first, end, tables) : nullptr;
        if (now != table)
            draft.add(ReplaceChildren{id, 0, table->rows.size(), now->rows});
    }
    for (const auto& [id, first, end] : tables.losing) {
        const std::vector<Ref<Row>> rows = find(id)->rows;
        std::vector<bool> isGoing(rows.size(), false);
        for (std::size_t i = first; i < end; ++i)
            isGoing[i] = isMine(rows[i]->marks);
        replaceRows(draft, id, withoutRows(rows, isGoing));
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

    Deletion deletion;
    deletion.last = to.block;
    std::vector<const Paragraph*> paragraphs;
    if (from.block == to.block) {
        paragraphs.push_back(std::get<Ref<Paragraph>>(path->levels.front().node).get());
    } else {
        paragraphs = paragraphsIn(before, range);
        CoveredTables covered(range, isSelection && coversStory(before, range));
        covered.add(path->story->blocks);
        for (const Table* table : covered.tables) {
            deletion.rows.push_back({table->id, 0, table->rows.size()});
            addGone(deletion, *table);
        }
    }
    for (const Paragraph* paragraph : paragraphs) {
        const auto length = static_cast<std::uint32_t>(paragraph->text.size());
        deletion.parts.push_back({paragraph, paragraph->id == from.block ? from.offset : 0,
                                  paragraph->id == to.block ? to.offset : length});
        if (paragraph->id != to.block && paragraph->id != kept)
            deletion.marks.push_back(paragraph);
    }
    carryOut(draft, before, *path->story, deletion);
}

void Revisions::deleteRows(Draft& draft, const TableArea& area) {
    const Document before = draft.document(); // holds the paragraphs
    const std::optional<BlockPath> path = findNode(before, area.table->id);
    if (!path)
        return;
    Deletion deletion;
    deletion.rows.push_back({area.table->id, area.firstRow, area.endRow});
    addGone(deletion, *area.table);
    for (std::size_t i = area.firstRow; i < area.endRow; ++i)
        walk(area.table->rows[i], [&deletion](BlockId /*id*/, const Paragraph* paragraph) {
            if (!paragraph)
                return;
            deletion.parts.push_back({paragraph, 0, static_cast<std::uint32_t>(paragraph->text.size())});
            deletion.marks.push_back(paragraph);
        });
    carryOut(draft, before, *path->story, deletion);
}

// The rows that go of this table, which are the last ones in the deletion.
void Revisions::addGone(Deletion& deletion, const Table& table) const {
    const Rows& rows = deletion.rows.back();
    for (std::size_t i = rows.first; i < rows.end; ++i)
        if (isMine(table.rows[i]->marks))
            walk(table.rows[i], [&deletion](BlockId id, const Paragraph* paragraph) {
                if (paragraph)
                    deletion.gone.insert(id);
            });
}

void Revisions::carryOut(Draft& draft, const Document& before, const Story& story, const Deletion& deletion) {
    const std::set<BlockId>& gone = deletion.gone;
    PairCounts pairs; // of the field markers that go or are marked
    for (const auto& [paragraph, start, end] : deletion.parts) {
        if (paragraph->objects.empty())
            continue;
        std::uint32_t begin = 0;
        for (const Run& run : paragraph->runs) {
            const std::uint32_t first = std::max(begin, start);
            const std::uint32_t last = std::min(run.end, end);
            begin = run.end;
            if (first < last && (gone.contains(paragraph->id) || isMine(run.marks) || !isDeleted(run.marks)))
                countPairs(sliceOf(*paragraph, first, last).objects, pairs);
        }
    }
    shared_ = pairs.empty() ? PairCounts() : sharedPairs(story);
    Tables tables{{}, gone, {}};
    if (!deletion.rows.empty())
        markRows(draft, deletion.rows, tables);
    for (const auto& [paragraph, start, end] : deletion.parts)
        if (start < end && !tables.done.contains(paragraph->id))
            deleteText(draft, paragraph->id, start, end);
    // Before the marks, since a paragraph with nothing else is empty for the join.
    deletePartners(draft, std::move(pairs));
    deleteLoneMarkers(draft, before); // of those of others that were in a row of mine
    // If the one with the end of the range goes as well, one before it may have to stay.
    const std::optional<BlockPath> last = findNode(draft.document(), deletion.last);
    const Ref<Paragraph> end = findParagraph(draft.document(), deletion.last);
    const bool isLastGoing = last && end && isDeleted(end->mark.marks);
    const auto mustStay = [&draft, &last, isLastGoing](BlockId id) {
        const std::optional<BlockPath> own = isLastGoing ? findNode(draft.document(), id) : std::nullopt;
        return own && parentOf(*own) == parentOf(*last) && isLastBetweenTables(draft.document(), id);
    };
    for (const Paragraph* paragraph : deletion.marks | std::views::reverse)
        if (!gone.contains(paragraph->id) &&
            (isMine(paragraph->mark.marks) || !tables.done.contains(paragraph->id)) &&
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
    if (!held || !marks || !marks->inserted) {
        removeParagraphMark(draft, id, true);
        return;
    }
    const Ref<RevisionInfo>& info = marks->inserted->info;
    const Paragraph& next = **held;
    ParagraphAttrs attrs = attrsOf(next);
    const Ref<RevisionMarks>& nextMarks = next.mark.marks;
    // After Enter the first paragraph still has what that changed in the second, with the older records, and
    // Enter leaves a record of all that it changed. The last paragraph of a paste is none of that.
    const bool isProps = next.propsChange && next.propsChange->info == info &&
                         *next.propsChange->old == *firstProps(*paragraph);
    const bool isMark = nextMarks && nextMarks->formatted && nextMarks->formatted->info == info;
    const Ref<PropsChange<RunProps>>& olderLook = marks->formatted;
    if (isProps) {
        attrs.props = paragraph->props;
        attrs.propsChange = paragraph->propsChange;
    }
    if (isMark) {
        RevisionMarks rest = *nextMarks;
        // Without an older record, only that of Enter knows the look: this end is formatted without one.
        attrs.mark.props = olderLook ? paragraph->mark.props : rest.formatted->old;
        rest.formatted = olderLook;
        attrs.mark.marks = rest.inserted || rest.deleted || rest.formatted
                               ? std::make_shared<const RevisionMarks>(rest)
                               : nullptr;
    }
    if (isProps || isMark)
        draft.add(SetBlockAttrs{next.id, attrs});
    // The properties that return with a rejection belong to the old text, or else to the old paragraph end,
    // but pasted paragraphs have others.
    const bool isNextOld = !nextMarks || !nextMarks->inserted;
    const bool isFirstOld = hasOldText(*paragraph) && (!isNextOld || !isAllDeleted(*paragraph));
    const Ref<ParagraphProps> old = isFirstOld          ? firstProps(*paragraph)
                                    : attrs.propsChange ? attrs.propsChange->old
                                                        : attrs.props;
    removeParagraphMark(draft, id, true);
    const Ref<Paragraph> joined = findParagraph(draft.document(), id);
    if (!joined || *firstProps(*joined) == *old)
        return;
    ParagraphAttrs result = attrsOf(*joined);
    result.propsChange =
        *result.props == *old
            ? nullptr
            : std::make_shared<const PropsChange<ParagraphProps>>(PropsChange<ParagraphProps>{info, old});
    draft.add(SetBlockAttrs{id, std::move(result)});
}

} // namespace de
