#pragma once

#include "core/edit/editor.h"
#include "core/edit/step.h"
#include "core/model/anchors.h"
#include "core/model/document.h"
#include "core/model/ids.h"
#include "core/model/nodes.h"
#include "core/style/resolver.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

namespace de {

struct BlockPath;

// Internal to src/core/commands: what the commands share. All may throw std::bad_alloc.

// A transaction in the making. It applies each step to a private copy of the document, so that the next one
// can be built from the result, and takes the caret along. Shares all content with the document.
class Draft {
public:
    Draft(const Document& document, Position caret) : document_(document), caret_(caret), before_(document) {}

    const Document& document() const { return document_; }
    Position caret() const { return caret_; }
    void moveCaret(Position caret) { caret_ = caret; }

    // A step that fails is kept but changes nothing here, so Editor::run() refuses the whole transaction with
    // its message.
    void add(const Step& step);
    // Whether a step removed or rebuilt content with paired field markers.
    bool touchesMarkers() const { return touchesMarkers_; }

    // Says that this paragraph now ends the section that another one did, which only add() can tell for
    // itself when it joins or splits.
    void moveSectionEnd(BlockId now, BlockId old) { sectionEnds_[now] = sectionEndOf(old); }
    // Which paragraph ended before the section that this one does now; nothing if none did.
    std::optional<BlockId> sectionEndOf(BlockId now) const;
    // Lets each section show the headers and footers that it did although others before it went: it names
    // them itself. A new section in the place of those shows what they did. Headers of the sections that went
    // are removed if nothing names them any more. finish() does this too. In sections.cpp.
    // Rejecting changes gives back what was there before: what only a tracked insertion that went has named
    // the others take only if no section names it, which would lose it. The same holds after
    // rejectsOwnMark() for a section of which the end is marked as deleted, since only rejecting can give
    // back what is in it.
    void keepHeaders(bool isRejecting = false);
    // Says that a tracked deletion takes back an insertion of its author.
    void rejectsOwnMark() { rejectsOwnMark_ = true; }
    // Takes the notes away of which a step took the last reference (SPEC 6.1). finish() does this too.
    void dropNotes();

    // For an edit that puts new sections into the document `before`: the text around them shows the headers
    // and footers that it did. The section behind them, number `behind` of `before`, is not changed. So the
    // new ones can name headers only where it does so itself; else they lose them, and the number of such
    // sections is given back. The first of them shows what that section does if it names none or has text of
    // it, from before the edit. Call it before keepHeaders(). In sections.cpp.
    std::size_t placeNewSections(const Document& before, bool hasTextBefore, std::size_t behind);

    // The caret ends as the selection, at the end of the grapheme cluster if it came to lie inside one.
    Transaction finish(UndoLabel label, CoalesceKey coalesce = CoalesceKey::None) const;

private:
    Document document_;
    Position caret_;
    Document before_; // since the last keepHeaders()
    // For paragraphs that end another section now the one that did before; nothing if none did.
    std::unordered_map<BlockId, std::optional<BlockId>> sectionEnds_;
    bool losesSection_ = false;
    bool rejectsOwnMark_ = false;
    std::set<StoryId> lostNotes_; // those of which a step took a reference
    std::vector<Step> steps_;
    bool touchesMarkers_ = false;
};

// Which section of `before` the caret of the draft is in, that was made from it without tracking.
std::size_t sectionLeft(const Draft& draft, const Document& before);

// Whether nothing of a section of the body is before the place. In sections.cpp.
bool startsSection(const Document& document, Position at);

// The paragraph with this ID, or null.
Ref<Paragraph> findParagraph(const Document& document, BlockId id);

// The start of the grapheme cluster around the offset, which may lie past the end.
std::uint32_t clusterStart(std::u16string_view text, std::uint32_t offset);

// Two places of one story in reading order.
struct Range {
    Position from, to;

    bool isEmpty() const { return from == to; }
};
// What a place inside is moved to the start of.
enum class Snap : std::uint8_t { Cluster, SurrogatePair };

// The range between two places in any order. Nothing if one is not in a paragraph, or they are in two
// stories.
std::optional<Range> rangeBetween(const Document& document, Position a, Position b,
                                  Snap snap = Snap::Cluster);

// The paragraphs that the range touches, in reading order. They live as long as the document.
std::vector<const Paragraph*> paragraphsIn(const Document& document, const Range& range);

// Builds one step for each paragraph that applyParagraphProps() is for and to which `change` gives new
// properties, but for tables as formatInTable() does. Nothing, or equal ones, leave it alone. The selection
// stays. The place is that in the innermost table around it.
using ChangeParagraph = std::function<std::optional<ParagraphProps>(const Paragraph&, const TablePlace&)>;
Transaction changeParagraphs(const EditContext& context, UndoLabel label, const ChangeParagraph& change);

// The paragraph directly before this one under the same parent, or null.
Ref<Paragraph> previousSibling(const Document& document, BlockId id);

// Whether the text is marked as deleted.
bool isDeleted(const Run& run);
// Whether that holds for all text of the paragraph.
bool isAllDeleted(const Paragraph& paragraph);

// The paragraph's properties without the list it is in, also if that is its style's. Nothing if it is in
// none.
std::optional<ParagraphProps> withoutList(const Document& document, const Paragraph& paragraph);

// The properties of a list item one level up, or without the list if it is at the top. Nothing if it is in
// none.
std::optional<ParagraphProps> outdented(const Document& document, const Paragraph& paragraph);

// The place at the start of the nearest paragraph after this one in its story, or at the end of the nearest
// one before it, at any depth.
std::optional<Position> placeAfter(const Document& document, BlockId paragraph);
std::optional<Position> placeBefore(const Document& document, BlockId paragraph);

// The run around the character at the offset, which must lie before the end.
const Run& runAt(const Paragraph& paragraph, std::uint32_t offset);

// The role of that character if it is a field marker, over which the caret steps, or else None.
MarkerRole markerAt(const Paragraph& paragraph, std::uint32_t offset);

// Whether that character is a note reference or in a link other than `around`: new text does not take its
// look. Nor does it take that of a field marker, which markerAt() tells.
bool hasOwnLook(const Paragraph& paragraph, std::uint32_t offset, const Ref<Link>& around);

// Whether [from, to) of a paragraph is inside an inline content control, so that a paragraph cannot end
// there: a caret strictly, a selection also if it is all that is in the control.
bool isInControl(const Document& document, BlockId paragraph, std::uint32_t from, std::uint32_t to);

// The same without the font of a sign, for other text.
Ref<RunProps> withoutSymbolFont(const Ref<RunProps>& props);

// How text looks that is put in the place of [from, to) (SPEC 5.5): like the character before it, else like
// the one after it, else like the paragraph's mark. In a link only strictly inside it, and never tracked.
// Field markers do not count at all. Links and note references before it are passed over; if nothing else is
// there, it has no formatting of its own. With `overDeleted`, deleted text beside the place does not count
// either. It never gets the font of a sign (RunProps::symbolFont). The end of the run is not set.
Run newRunAt(const Paragraph& paragraph, std::uint32_t from, std::uint32_t to, bool overDeleted = false);

// How the first selected character looks that is in no link and neither a note reference nor a field marker,
// or null if there is none. With `overDeleted`, deleted characters do not count. Without the font of a sign.
Ref<RunProps> firstLook(const Document& document, const Range& range, bool overDeleted);

// What a paragraph becomes when the next one is joined to it (SPEC 5.5): the properties of the first one that
// has text, or else of the second, and always the mark of the second.
JoinParagraphs joinOf(const Paragraph& first, const Paragraph& second);
// The same if the caller decides whether the first one counts as empty.
JoinParagraphs joinOf(const Paragraph& first, const Paragraph& second, bool isFirstEmpty);

// What holds the node, as steps name it.
ParentId parentOf(const BlockPath& path);

// How many tables, content controls and contents lists are around the node, or are the node
// (DocumentLimits::blockNesting).
std::size_t nestingOf(const BlockPath& path);

// Where the node is in the innermost table around it (or around its parent at this level of the path).
TablePlace tablePlace(const BlockPath& path, std::size_t level = 0);

// How wide a line of text can be in the section, in every one of its columns.
Emu textWidth(const SectionProps& section);
// How wide a line of text can be for this block, to which the path leads: what the page or the cell around it
// leaves, in the narrowest column. Starts from this level of the path.
Emu availableWidth(const Document& document, const BlockPath& path, BlockId block, std::size_t level = 0);

// The place at the start of the first paragraph in the block, or nothing if it has none.
std::optional<Position> startOf(const Block& block);
// The same for the story, or Position{}.
Position startOf(const Story& story);

// The step that replaces the old children from `first` on, but only those between the first and the last that
// changed. Nothing if none did.
template <class Nodes, class Same>
std::optional<ReplaceChildren> stepForChanged(const ParentId& parent, std::size_t first, const Nodes& old,
                                              const Nodes& now, const Same& same) {
    const auto [oldFrom, nowFrom] = std::ranges::mismatch(old, now, same);
    const auto [oldTo, nowTo] =
        std::ranges::mismatch(std::ranges::subrange(oldFrom, old.end()) | std::views::reverse,
                              std::ranges::subrange(nowFrom, now.end()) | std::views::reverse, same);
    const Nodes added(nowFrom, nowTo.base());
    const auto count = static_cast<std::size_t>(oldTo.base() - oldFrom);
    if (count == 0 && added.empty())
        return {};
    return ReplaceChildren{parent, first + static_cast<std::size_t>(oldFrom - old.begin()), count, added};
}
template <class Nodes, class Same>
void replaceChanged(Draft& draft, const ParentId& parent, std::size_t first, const Nodes& old,
                    const Nodes& now, const Same& same) {
    if (const std::optional<ReplaceChildren> step = stepForChanged(parent, first, old, now, same))
        draft.add(*step);
}

// Puts blocks at the caret. What is before it in its paragraph stays there, and what is behind it comes after
// the blocks, also if that is nothing: so there is always a paragraph at the end. The caret goes to the start
// of that. The paragraph is split if there is text before the caret, if the blocks cannot come first in a
// contents list (4.3, rule 1), or if `mustSplit`. For that, a first half without text is plain. Returns
// whether it was, or nothing if there is no such paragraph.
std::optional<bool> insertBlocks(Draft& draft, const std::vector<Block>& blocks, IdSource& ids,
                                 bool mustSplit = false);

// Whether this block may go although it is the first in some FieldBlock, which must start with a paragraph
// (4.3, rule 1): `next` comes in its place, or after it in its list.
bool mayGoFromStart(const BlockPath& path, const Block& next);

// Takes away one paragraph's mark, for deletions and for resolving tracked ones. It joins the paragraph with
// the next block if that is a paragraph. Otherwise the edge rules of SPEC 6.5 apply: an empty paragraph goes,
// and what was in it moves to the next place, unless it ends its container or starts a FieldBlock that must
// start with one (4.3, rule 1). One that stays gets an untracked mark. With `overDeleted`, a paragraph with
// nothing but deleted text counts as empty when it is joined. With `isInRange` it is not the first paragraph
// of what is deleted: when it goes, what was in it moves to the end of the paragraph before it, in any
// container.
void removeParagraphMark(Draft& draft, BlockId paragraph, bool overDeleted = false, bool isInRange = false);

// The blocks with a place in them: the caret or the end of an anchor.
std::set<BlockId> blocksWithPlaces(const Draft& draft);
// Puts changed versions of paragraphs in their place that are in tables of this story, which is that of the
// draft now. One step does it for each outermost table, since each copies its row list. Takes them out of
// the map. The others are left: those that are in no table, and those with a place in them and text of
// another length.
void replaceInTables(Draft& draft, const Story& story, std::map<BlockId, Ref<Paragraph>>& changed);
// The blocks with changed versions of paragraphs, at any depth, in their place, or nothing if none is there.
// Takes them out of the map. All other nodes stay shared.
std::optional<BlockList> withParagraphs(const BlockList& blocks, std::map<BlockId, Ref<Paragraph>>& changed);
// As replaceInTables() for paragraphs of one table that is no part of another and in which all have their old
// text. Adds the step, and empties the map.
void formatInTable(std::vector<Step>& steps, const Ref<Table>& table,
                   std::map<BlockId, Ref<Paragraph>>& changed);

// An empty paragraph with this ID.
Ref<Paragraph> emptyWith(BlockId id);
// Gives a table these rows. Without any it goes, and leaves an empty paragraph if it was alone in its list.
void replaceRows(Draft& draft, BlockId table, const std::vector<Ref<Row>>& rows);

// Deletes everything in the range, in any nesting, by the rules of SPEC 5.5. The document obeys rule 1 of 4.3
// after each step.
// - Paragraphs, tables, containers and opaque blocks that lie between the ends go. A selected paragraph mark
//   goes as removeParagraphMark() says, so ends that become neighbours are joined.
// - A table or container with an end of the range inside is only partly covered. It keeps its structure, all
//   rows and cells included. A cell or container in which nothing is left keeps one empty paragraph, which
//   looks like its last one.
// - Field markers whose partners were deleted go too, wherever they are (4.6).
// `overDeleted` is that of removeParagraphMark().
void deleteRange(Draft& draft, const Range& range, bool overDeleted = false);

// Moves the caret out of the inline content controls that it is strictly inside of, to their start, or to
// their end if only deleted text is left on the way there.
void leaveControls(Draft& draft);

// If the range is all of a story from its first to its last position, leaves one empty paragraph of it, which
// looks like the last one and has its mark, as if all were joined. Returns false and does nothing if the
// range is less, or lies in one paragraph, around which everything stays: then deleteRange() is right. For
// selections; one key press or an input method may reach both ends and still not mean what is around them.
bool deleteStory(Draft& draft, const Range& range);
// Whether it would.
bool coversStory(const Document& document, const Range& range);

// What stays of all that is in a cell or container when it is deleted: one empty paragraph.
BlockList emptied(const BlockList& blocks);

// The document without the range, by deleteRange(), or deleteStory() if that is right for a selection. The
// caret is where it was.
Draft withoutRange(const Document& document, const Range& range, bool isSelection, bool overDeleted);

// Removes an empty paragraph, if the edge rules of SPEC 6.5 let it go and it does not separate two tables.
void removeEmptyParagraph(Draft& draft, BlockId paragraph);
// Whether they would, if this paragraph were empty. With `overDeleted`, what is marked as deleted beside it
// does not count.
bool mayGoIfEmpty(const Document& document, BlockId paragraph, bool overDeleted = false);
// Whether nothing is left of this paragraph or table once all deletions are accepted and it is joined with
// what follows.
bool willGo(const Block& block);
// Whether all rows of this block, which is a table, are inserted, so that it goes if they are rejected.
bool isInsertedTable(const Block& block);
// Whether the paragraph has no text but deleted text, and is all that keeps two tables apart once the
// deletions around it are accepted.
bool isLastBetweenTables(const Document& document, BlockId paragraph);

// Calls visit(note) for the references to notes among the objects, those in saved field results included.
template <class Visit> void eachNote(const std::vector<InlineObject>& objects, const Visit& visit) {
    for (const InlineObject& object : objects) {
        if (const auto* note = std::get_if<Ref<NoteRef>>(&object))
            visit(**note);
        else if (const auto* field = std::get_if<Ref<Field>>(&object))
            eachNote((*field)->cached.objects, visit);
    }
}

// How many markers each field has, those in saved field results included.
using PairCounts = std::map<PairId, std::size_t>;
void countPairs(const std::vector<InlineObject>& objects, PairCounts& counts);
// The roles of the markers of each group, in reading order. A group whose roles are not the same after an
// edit lost a marker, or has one in the wrong order.
using MarkerRoles = std::map<PairId, std::vector<MarkerRole>>;
void addRoles(const Story& story, MarkerRoles& roles);

// What becomes of a field marker with this run in a saved field result: its new run, or nothing if it goes.
using ChangeMarker = std::function<std::optional<Run>(PairId, const Run&)>;
// The field with the markers in its saved result changed, at any depth. The very same if none changes.
// Recurses with the nesting of fields, which importers and commands cap (SPEC 8.6).
Ref<Field> withMarkers(const Ref<Field>& field, const ChangeMarker& change);
// The paragraph with another object in the place of the one at the offset.
Ref<Paragraph> withObject(const Paragraph& paragraph, std::uint32_t offset, InlineObject object);

// Deletes the field markers in the caret's story that lost a partner, or came before one that they followed,
// since `before`, a version in which all groups were complete. For edits that take out content by other means
// than deleteRange(). A field whose saved result holds such a marker stays, without it (SPEC 4.6). `isPart`:
// the draft was made from a part of that version, so that it is to look also if no step of it took a marker.
void deleteLoneMarkers(Draft& draft, const Document& before, bool isPart = false);

// For steps that moved blocks to other cells since `before`, so that they are in another order. An anchor
// whose ends have changed places then runs from the start of the first to the end of the last of the
// paragraphs left that it touched. An end in a paragraph of `dropped`, which is gone, goes to the place
// there, and an anchor does not go for that.
void moveAnchors(Draft& draft, const Document& before,
                 const std::unordered_map<BlockId, Position>& dropped = {});
// The anchors of `now` with the first of these rules.
Ref<AnchorTable> withMovedAnchors(const Document& before, const Document& now);

} // namespace de
