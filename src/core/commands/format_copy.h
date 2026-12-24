#pragma once

#include "core/edit/editor.h"
#include "core/model/properties.h"

namespace de {

// Taking the formatting from one place to another, and away (SPEC 10). See text.h for what holds for all
// commands. The selection stays.

// How a place looks, to give it to others in the same document. A plain value.
struct CopiedFormat {
    RunProps text;            // effective, of the first selected text or of what is typed next
    ParagraphProps paragraph; // what the first paragraph has itself, its style and list included
};
CopiedFormat copyFormat(const EditContext& context);

// Gives the selected text that look, with only the direct formatting that this takes, and the saved results
// of fields in it too. A paragraph that is selected from its first character to its last gets the formatting
// of the paragraph as well. At a caret it is for the next typed text, and in an empty paragraph also for
// that. The language, the direction and links of text stay, and tracked changes. A style or list that the
// document has no more is left out.
Transaction pasteFormat(const EditContext& context, const CopiedFormat& format);

// Takes the direct formatting and the character style off the same text and paragraphs. The style of a
// paragraph, its direction and its place in a list stay, and what pasteFormat() leaves alone.
Transaction clearFormat(const EditContext& context);

} // namespace de
