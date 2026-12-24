#pragma once

#include "core/base/result.h"
#include "core/edit/editor.h"
#include "core/edit/step.h"
#include "core/model/anchors.h"
#include "core/model/block_list.h"
#include "core/model/document.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace de {

// Copying a selection and pasting it, in the same document or another one (SPEC 5.5). All functions may throw
// std::bad_alloc.

// A piece of a document as a value of its own. It shares nodes with the document it came from, but only those
// that it needs, and stays valid whatever happens to that. Any thread may read it.
struct Slice {
    // The body holds the blocks, in which no change is tracked; it may also end with a table, unlike that of
    // a document. The other stories are the notes and comments that the blocks refer to, and the anchors are
    // those that lie in all of these. The style sheet and the numbering are the whole ones, shared.
    // `content.id` is that of the document the slice was copied from.
    Document content;
    // Whether the last block is a paragraph that was selected without its end, so that the text after a paste
    // goes on in it. If it is the only block, the slice is text for the inside of a paragraph.
    bool openEnd = false;
    // Whether the slice is such text, and all that its paragraph has.
    bool isAllText = false;

    bool isEmpty() const;
};

// Copies what is selected, as if all tracked changes in it were accepted.
// - A selection inside one paragraph gives its text, also if that is all of it.
// - A paragraph end that is selected belongs to the slice: up to the start of a paragraph, the slice ends
//   with a closed one before that.
// - Of a table with an end of the selection inside, all rows from the first to the last that are touched are
//   copied, with all their cells; what is not selected in them is left out, so a cell may be empty. If both
//   ends are in one cell, only its content is copied.
// - A Wrapper or FieldBlock with an end inside is left out, and the selected blocks in it are copied. If a
//   selection goes from the first to the last place of a story, over more than one paragraph, nothing counts
//   as partly selected.
// - An anchor is copied only if both of its ends are selected.
// An empty selection gives an empty slice.
Slice copySlice(const Document& document, const Selection& selection);

// What a paste leaves out, for the UI to put in words. An anchor of which all content is left out counts as
// what it is. IDs, which are always new, and data of a list that does not show are not counted.
enum class Dropped : std::uint8_t {
    OpaqueContent,     // content that Editions keeps but does not understand, from another document, or a
                       // block of it with tracking on
    ContentControl,    // only the control around content that is pasted; from another document, into a line,
                       // or with tracking on
    ImageDetails,      // effects of a picture, which is pasted; from another document
    Note,              // a reference where none may be, or without a note
    Comment,           // a thread where none may be, or that is not complete
    Bookmark,          // its name is taken; a hidden one, whose name starts with `_`, gets a new name instead
    Field,             // only the field around text that is pasted; from another document, or not all copied,
                       // or a contents list with tracking on
    SectionBreak,      // where no section may end
    HeadersAndFooters, // of a section, from another document, or where the text behind would show them
    EmptyTable,        // one without rows, with tracking on
    UnknownFormatting  // that depends on its document or may hold a name; styles and lists without definition
};
using DropReport = std::map<Dropped, std::size_t>; // how many of each

// A slice made to fit one place, with IDs that are all new.
struct PreparedSlice {
    std::vector<Step> definitions; // styles, lists, notes and comments that the target does not have
    std::vector<Block> blocks;
    bool openEnd = false;              // as in Slice
    bool isInline = false;             // one paragraph, of which the text goes inside another one
    bool bringsProps = false;          // that is inline and gives the other one its properties as well
    std::vector<AnchorRecord> anchors; // places in `blocks`, and in the stories in `definitions`
    DropReport dropped;
};

// Does everything about a paste that depends on where it goes, and changes nothing but the source of IDs.
// Strictly inside an inline content control the result is always inline: paragraph ends become line breaks,
// and tables become text with tabs between the cells and line breaks between the rows.
//
// The slice may come from a file: whatever is in it, the result is an Error or leads to a paste that the
// Editor accepts or refuses. An Error names the limit in DocumentLimits that the paste would break.
// The time gives numbers to hidden bookmarks that need a new name.
Result<PreparedSlice> prepareSlice(
    const Slice& slice, const Document& target, Position at, IdSource& ids,
    const WallClock& wallClock = [] { return std::chrono::system_clock::now(); });

// Puts the slice in the place of the selection, as one undo step, with the caret behind it.
// - Text of one paragraph goes into the target paragraph. That gets the properties of the copied one if the
//   slice has all of its text, and the target is empty, in the default style and without direct paragraph
//   formatting.
// - Of a longer slice, a first paragraph goes on after the text before the caret, or keeps its properties if
//   there is none (joinOf). The text behind the caret goes on after an open end; otherwise it is, even if
//   empty, a paragraph of its own.
// - Cells, copied as selectedCells() says, fill those of a table one by one, from the first that the
// selection
//   touches on, and the table gets the rows and columns that are missing. An Error says so if they are merged
//   in different ways.
// With tracking on, what is pasted is marked as inserted, behind the old text, which is marked as deleted
// (SPEC 6.4). Containers and opaque blocks cannot be marked: they are left out, and the blocks in them are
// pasted.
// `dropped`, if given, receives what was left out. With nothing to paste, the selection stays and there is no
// step.
Result<Transaction> pasteSlice(const EditContext& context, const Slice& slice, DropReport* dropped = nullptr);

// Text without formatting, for and from other programs.
//
// Paragraphs, line breaks and page breaks end with a newline, cells of a table with a tab but for the last
// one of a row. A field gives its saved result; pictures, notes and content that Editions does not understand
// give nothing.
std::u16string plainText(const Slice& slice);

// Puts text from anywhere in the place of the selection, as one undo step, with the caret behind it. It looks
// like typed text. CR, LF, CRLF, NEL, form feed and U+2029 end a paragraph, and the new ones get the
// properties of that with the selection; vertical tab and U+2028 are line breaks. Characters that no document
// may hold become U+FFFD. An Error names the limit in DocumentLimits that the text would break.
Result<Transaction> pasteText(const EditContext& context, std::u16string_view text);

} // namespace de
