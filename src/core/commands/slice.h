#pragma once

#include "core/base/result.h"
#include "core/edit/editor.h"
#include "core/edit/step.h"
#include "core/model/anchors.h"
#include "core/model/block_list.h"
#include "core/model/document.h"

#include <cstddef>
#include <cstdint>
#include <map>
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
    // Whether the first paragraph was copied without its beginning, and the last one without its end. Such an
    // end is joined with the text around it. Without meaning if there is another block.
    bool openStart = false, openEnd = false;

    bool isEmpty() const;
};

// Copies what is selected, as if all tracked changes in it were accepted.
// - A selection inside one paragraph gives its text, open at both ends, also if that is all of it.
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
// what it is. Nothing counts IDs, which are always new.
enum class Dropped : std::uint8_t {
    OpaqueContent,     // content that Editions keeps but does not understand, from another document
    ContentControl,    // only the control around content that is pasted; from another document or into a line
    ImageDetails,      // effects of a picture, which is pasted; from another document
    Note,              // a reference where none may be, or without a note
    Comment,           // a thread that is not complete
    Bookmark,          // its name is taken; not counted if that is hidden, that is, starts with `_`
    Field,             // only the field around text that is pasted; from another document, or not all copied
    SectionBreak,      // where no section may end
    HeadersAndFooters, // of a section, from another document
    UnknownFormatting  // that depends on its document or may hold a name; styles and lists without definition
};
using DropReport = std::map<Dropped, std::size_t>; // how many of each

// A slice made to fit one place, with IDs that are all new.
struct PreparedSlice {
    std::vector<Step> definitions; // styles, lists, notes and comments that the target does not have
    std::vector<Block> blocks;
    bool openStart = false, openEnd = false; // as in Slice; true only if there is a paragraph at that end
    std::vector<AnchorRecord> anchors;       // places in `blocks`, and in the stories in `definitions`
    DropReport dropped;

    // Whether it is text for the inside of one paragraph.
    bool isInline() const { return blocks.size() == 1 && openStart && openEnd; }
};

// Does everything about a paste that depends on where it goes, and changes nothing but the source of IDs.
// Strictly inside an inline content control the result is always inline: paragraph ends become line breaks,
// and tables become text with tabs between the cells and line breaks between the rows.
//
// The slice may come from a file: whatever is in it, the result is an Error or leads to a paste that the
// Editor accepts or refuses. An Error names the limit in DocumentLimits that the paste would break.
Result<PreparedSlice> prepareSlice(const Slice& slice, const Document& target, Position at, IdSource& ids);

// Puts the slice in the place of the selection, as one undo step, with the caret behind it. Text of one
// paragraph goes into the target paragraph. Of a longer slice, the ends that are open are joined with the
// text around them as after a deletion (joinOf); a closed one gets a paragraph end between. `dropped`, if
// given, receives what was left out. With nothing to paste, the selection stays and there is no step.
Result<Transaction> pasteSlice(const EditContext& context, const Slice& slice, DropReport* dropped = nullptr);

} // namespace de
