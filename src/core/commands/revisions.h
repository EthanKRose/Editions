#pragma once

#include "core/commands/draft.h"
#include "core/commands/tables.h"
#include "core/edit/editor.h"
#include "core/edit/step.h"
#include "core/model/ids.h"
#include "core/model/inline.h"
#include "core/model/nodes.h"
#include "core/model/properties.h"
#include "core/model/revisions.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace de {

// Internal to src/core/commands: the tracking policy (SPEC 6.4). The commands say what to insert, delete or
// format, and this decides between marking it and doing it for real. With tracking off it does everything for
// real. All may throw std::bad_alloc. track_deletion.cpp, track_insertion.cpp and track_columns.cpp have the
// larger parts.

// The time in UTC as files hold it, such as 2026-12-22T14:05:09Z.
std::string revisionDate(std::chrono::system_clock::time_point time);

// The policy for one user action, with one RevisionInfo for all that it does. Refers to the context.
class Revisions {
public:
    explicit Revisions(const EditContext& context) : context_(context) {}

    bool isOn() const { return context_.tracking; }
    // Me, now. Made when it is first asked for.
    const Ref<RevisionInfo>& info();

    // Whether I inserted what has these marks, so that deleting it is for real.
    bool isMine(const Ref<RevisionMarks>& marks) const;
    // Whether the paragraph has no text. With tracking on, deleted text does not count.
    bool isEmpty(const Paragraph& paragraph) const;
    // Whether new text can take the place of [from, to) in one step: if nothing there has to be marked.
    bool isReplaceable(const Paragraph& paragraph, std::uint32_t from, std::uint32_t to) const;

    // Deletes the range: with tracking off as deleteRange(), and as deleteStory() if a selection covers all
    // of a story. Otherwise it goes run by run, row by row and mark by mark. Of field markers it takes the
    // partners along, wherever they are. Tables lose rows only if they lie wholly in the range, containers
    // and opaque blocks stay. The mark of `kept` stays as it is: new text goes into that paragraph.
    void deleteRange(Draft& draft, const Range& range, bool isSelection, BlockId kept = {});
    // As removeEmptyParagraph().
    void removeEmptyParagraph(Draft& draft, BlockId paragraph);
    // The touched rows and all in them; the caret goes where the steps take it. Only with tracking on, as the
    // next three.
    void deleteRows(Draft& draft, const TableArea& area);
    // All that is in the cells, which stay with the last paragraph end in each.
    void deleteCells(Draft& draft, const SelectedCells& selected);
    // The touched columns: marks the cells that lie wholly in them. Cells of mine, or in rows of mine, go for
    // real if no other cell lies in their columns, but not with text that somebody else inserted. The others
    // then get their widths back, unless the whole table is mine.
    void deleteColumns(Draft& draft, const TableArea& area, IdSource& ids);
    // The document without the range, but with marks on what stays, and the caret where new text goes.
    // `untracked` has deleted the range for real.
    Draft withMarks(const Range& range, bool isSelection, const Draft& untracked);
    // Puts blocks, which inserted() has marked and of which none is a container, at the caret, behind text
    // that is deleted there. Accepted, this does what de::insertBlocks() does and then, with `openEnd`, a
    // join of the last block with what is behind it, and of a first paragraph with text before it; rejected,
    // it leaves nothing. `like` is the paragraph with the caret without tracking. With `keepsApart`, a
    // paragraph stays between a table before the caret and the blocks. The caret goes behind the blocks.
    // Returns where the text of the first block went, if that is another paragraph now.
    std::optional<Position> insertBlocks(Draft& draft, const Paragraph& like, std::vector<Block> blocks,
                                         bool openEnd, bool keepsApart, IdSource& ids);
    // Where new text goes that replaces a range: behind the deleted text, but on the side of an edge that no
    // join crosses where it would be without tracking. `untracked` has deleted the range for real.
    static Position placeBehind(const Document& document, const Range& range, bool isSelection,
                                const Draft& untracked);

    // The run of text that is to go, marked as deleted. Nothing if it goes for real.
    std::optional<Run> deleted(Run run);
    // The run of text that takes the place of [from, to), marked as inserted. If I have inserted the text
    // there or next to it in this minute, it takes over the RevisionInfo of that.
    Run inserted(const Paragraph& paragraph, std::uint32_t from, std::uint32_t to, Run run);
    // A block or row with all in it, marked as inserted. It must not be tracked, but for cells. The same one
    // with tracking off.
    Block inserted(const Block& block);
    Ref<Row> inserted(const Ref<Row>& row);
    // The marks of a new paragraph end; null with tracking off. It keeps the record of a change of formatting
    // that `old`, the end before which it is inserted, has, for taking the insertion back.
    Ref<RevisionMarks> insertedMark(const ParagraphMark& old = {});

    // The same with new formatting, and a record of the old one if it needs one.
    Run formatted(Run run, const Ref<RunProps>& now);
    ParagraphMark formatted(ParagraphMark mark, const Ref<RunProps>& now);
    ParagraphAttrs formatted(ParagraphAttrs attrs, const Ref<ParagraphProps>& now);
    // The same for the second half after Enter. If that changes something, there is always a record of it,
    // even if it gives back what was there before an older change: taking Enter back looks for it.
    ParagraphMark formattedByEnter(ParagraphMark mark, const Ref<RunProps>& now);
    ParagraphAttrs formattedByEnter(ParagraphAttrs attrs, const Ref<ParagraphProps>& now);
    // The same for a table, row or cell. There is a record only of what rejecting it gives back.
    Table formatted(Table table, const Ref<TableProps>& now);
    Row formatted(Row row, const Ref<RowProps>& now);
    Cell formatted(Cell cell, const Ref<CellProps>& now);
    // The same for a paragraph of the document, or its end. What Enter changed in it stays one change with
    // the paragraph end that it inserted.
    ParagraphAttrs formatted(const Document& document, const Paragraph& paragraph,
                             const Ref<ParagraphProps>& now);
    ParagraphMark formatted(const Document& document, const Paragraph& paragraph, const Ref<RunProps>& now);

private:
    // Whether I made this change in the action that inserted the end of the paragraph before this one.
    bool isFromInsertedEnd(const Document& document, const Paragraph& paragraph,
                           const Ref<RevisionInfo>& info);
    template <class Node, class Props> Node formattedNode(Node node, const Ref<Props>& now);
    Ref<RevisionMarks> formattedMarks(const Ref<RevisionMarks>& marks, const RunProps& now,
                                      const Ref<RunProps>& before);
    Ref<RevisionMarks> deletedMarks(const Ref<RevisionMarks>& marks);
    // A part of a paragraph's text with one run, of which all goes or all is marked.
    struct Segment;
    std::vector<Segment> segmentsOf(const Paragraph& paragraph, std::uint32_t from, std::uint32_t to);
    static InlineSlice leftOf(const Paragraph& paragraph, std::span<const Segment> segments);
    void deleteText(Draft& draft, BlockId id, std::uint32_t from, std::uint32_t to);
    // The paragraph without this text, or with marks on it.
    Ref<Paragraph> deletedIn(const Paragraph& paragraph, std::uint32_t from, std::uint32_t to);
    // What one deletion takes, and how: see track_deletion.h.
    struct Part;
    struct Rows;
    struct Deletion;
    void addRows(Deletion& deletion, const Table& table, const Rows& rows) const;
    // Returns what goes from cells that show what rows that went did.
    DroppedParagraphs carryOut(Draft& draft, const Document& before, const Story& story,
                               const Deletion& deletion);
    // The same for all in tables, with one step for each of them. What needs a step of its own stays as it
    // is: text that goes for real in a paragraph with a place in it, and what goes around such a paragraph.
    struct Tables;
    void markTables(Draft& draft, const Deletion& deletion, Tables& tables);
    template <class Node> Ref<Node> marked(const Ref<Node>& node, Tables& tables, bool isWaiting);
    Ref<Table> marked(const Ref<Table>& table, Tables& tables, bool isWaiting);
    Ref<Paragraph> marked(const Ref<Paragraph>& paragraph, Tables& tables, bool isWaiting);
    static Ref<OpaqueBlock> marked(const Ref<OpaqueBlock>& block, Tables& tables, bool isWaiting);
    Ref<Cell> joined(const Ref<Cell>& cell, Tables& tables);
    void deleteMark(Draft& draft, BlockId paragraph);
    void deletePartners(Draft& draft, const PairCounts& pairs);
    PairCounts sharedPairs(const Story& story) const;
    // Whether the object goes for real if it is deleted: also its partners are mine, if it is a field marker.
    bool goesForReal(const InlineObject& object, const Ref<RevisionMarks>& marks) const;
    bool holdsOthers(const Cell& cell) const;
    template <class Node> Ref<Node> insertedNode(const Ref<Node>& node);

    const EditContext& context_;
    Ref<RevisionInfo> info_;
    Ref<RevisionMarks> onlyDeleted_;  // shared by all untracked text that is marked
    Ref<RevisionMarks> onlyInserted_; // the same for new blocks
    PairCounts shared_;               // the fields of which not all markers are mine
    // The insertions of paragraph ends in the context's document, which holds them. Empty before the first
    // use.
    std::optional<std::unordered_set<const RevisionInfo*>> insertedEnds_;
};

// Text as a document may hold it, with line breaks for line ends.
std::u16string typed(std::u16string_view text);

// The document with new inline content in the place of the range, tracked if that is on, and the caret behind
// it. `content` gives text and objects, which all look like its first run, or without any like what is new
// (SPEC 5.5).
using MakeContent = std::function<InlineSlice(const Ref<RunProps>& look)>;
Draft replacedBy(const EditContext& context, const Range& range, bool isSelection,
                 const MakeContent& content);

// The document after Enter in the place of the range, tracked if that is on, with the caret in the second
// half: a line break inside an inline content control, else a new paragraph. `untracked` is what
// withoutRange() gives.
Draft paragraphEndedAt(const EditContext& context, const Range& range, const Draft& untracked);

// Takes away a paragraph mark that somebody inserted, as rejecting that does (SPEC 6.5): the next paragraph
// gets back the formatting, with older records, that Enter changed in the same action, and
// removeParagraphMark() joins the two. A first paragraph with nothing but deleted text counts as empty.
void rejectParagraphMark(Draft& draft, BlockId paragraph);
// What the two become then, if `next` is that paragraph and the first one's end was inserted by `info`.
ParagraphAttrs attrsWithoutEnd(const Paragraph& paragraph, const Ref<RevisionInfo>& info,
                               ParagraphAttrs next);

} // namespace de
