#pragma once

#include "core/base/result.h"
#include "core/edit/editor.h"
#include "core/model/anchors.h"
#include "core/model/document.h"
#include "core/model/ids.h"

#include <optional>

namespace de {

// Footnotes (SPEC 5.5, 6.1). See text.h for what holds for all commands. A reference is one letter of the
// text, so every deletion takes it like one. The note goes with the last reference to it, in the same undo
// step; with tracking on that is when the deletion is accepted, or the insertion rejected.

// Puts a reference behind the selection, which stays, and an empty note with the caret in it. Text of a new
// note begins with a space, which keeps it apart from its number. Refuses a place outside the body.
Result<Transaction> insertFootnote(const EditContext& context);

// Deletes the note that the caret is in, or that has its reference selected or beside the caret, with that.
// The caret goes to where the reference was. Refuses a place without a note.
Result<Transaction> deleteFootnote(const EditContext& context);

// Where the first reference to the note is, for the way back from a note. Nothing if there is none, or only
// one in the saved result of a field.
std::optional<Position> referenceTo(const Document& document, StoryId note);

} // namespace de
